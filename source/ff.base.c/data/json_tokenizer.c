#include "pch.h"
#include "base/assert_check.h"
#include "data/json_tokenizer.h"

static INIT_ONCE s_json_c_numeric_locale_once = INIT_ONCE_STATIC_INIT;
static _locale_t s_json_c_numeric_locale;

static BOOL CALLBACK init_json_c_numeric_locale(PINIT_ONCE init_once, PVOID parameter, PVOID* context)
{
    s_json_c_numeric_locale = _create_locale(LC_NUMERIC, "C");
    return TRUE;
}

static _locale_t json_c_numeric_locale(void)
{
    FF_CHECK_RET_VAL(InitOnceExecuteOnce(&s_json_c_numeric_locale_once, init_json_c_numeric_locale, NULL, NULL), NULL);
    return s_json_c_numeric_locale;
}

static bool is_json_space(char ch)
{
    return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n';
}

static bool is_json_digit(char ch)
{
    return ch >= '0' && ch <= '9';
}

static bool is_json_hex_digit(char ch)
{
    return is_json_digit(ch) || (ch >= 'a' && ch <= 'f') || (ch >= 'A' && ch <= 'F');
}

static bool is_json_alpha(char ch)
{
    return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z');
}

static char current_char(const ff_json_tokenizer* tokenizer)
{
    return tokenizer->pos < tokenizer->end ? *tokenizer->pos : '\0';
}

static char next_char(ff_json_tokenizer* tokenizer)
{
    return ++tokenizer->pos < tokenizer->end ? *tokenizer->pos : '\0';
}

static char peek_next_char(const ff_json_tokenizer* tokenizer)
{
    return tokenizer->pos + 1 < tokenizer->end ? tokenizer->pos[1] : '\0';
}

static bool skip_digits(ff_json_tokenizer* tokenizer, char* ch)
{
    FF_CHECK_RET_VAL(is_json_digit(*ch), false);

    do
    {
        *ch = next_char(tokenizer);
    }
    while (is_json_digit(*ch));

    return true;
}

static bool skip_identifier(ff_json_tokenizer* tokenizer, char* ch)
{
    FF_CHECK_RET_VAL(is_json_alpha(*ch), false);

    do
    {
        *ch = next_char(tokenizer);
    }
    while (is_json_alpha(*ch) || is_json_digit(*ch));

    return true;
}

static bool skip_number(ff_json_tokenizer* tokenizer, char* ch)
{
    if (*ch == '-')
    {
        *ch = next_char(tokenizer);
    }

    // JSON allows a single leading zero and nothing after it, so "01" is two tokens, not one.
    if (*ch == '0')
    {
        *ch = next_char(tokenizer);
        FF_CHECK_RET_VAL(!is_json_digit(*ch), false);
    }
    else
    {
        FF_CHECK_RET_VAL(skip_digits(tokenizer, ch), false);
    }

    if (*ch == '.')
    {
        *ch = next_char(tokenizer);
        FF_CHECK_RET_VAL(skip_digits(tokenizer, ch), false);
    }

    if (*ch == 'e' || *ch == 'E')
    {
        *ch = next_char(tokenizer);

        if (*ch == '-' || *ch == '+')
        {
            *ch = next_char(tokenizer);
        }

        FF_CHECK_RET_VAL(skip_digits(tokenizer, ch), false);
    }

    return true;
}

// Validates one UTF-8 sequence starting at 'pos' and returns its length, or 0 if it is not well
// formed. The ranges reject the things a naive decoder lets through: overlong encodings, which
// smuggle ASCII past filters, surrogates, which are not encodable, and anything past U+10FFFF.
static size_t utf8_sequence_length(const char* pos, const char* end)
{
    uint8_t lead = (uint8_t)*pos;

    if (lead < 0x80)
    {
        return 1;
    }

    size_t length;
    uint32_t code_point;

    if (lead >= 0xC2 && lead <= 0xDF)
    {
        length = 2;
        code_point = (uint32_t)(lead & 0x1F);
    }
    else if (lead >= 0xE0 && lead <= 0xEF)
    {
        length = 3;
        code_point = (uint32_t)(lead & 0x0F);
    }
    else if (lead >= 0xF0 && lead <= 0xF4)
    {
        length = 4;
        code_point = (uint32_t)(lead & 0x07);
    }
    else
    {
        // A continuation byte with no lead, or 0xC0/0xC1, which are only ever overlong.
        return 0;
    }

    if ((size_t)(end - pos) < length)
    {
        return 0;
    }

    for (size_t i = 1; i < length; i++)
    {
        uint8_t next = (uint8_t)pos[i];

        if ((next & 0xC0) != 0x80)
        {
            return 0;
        }

        code_point = (code_point << 6) | (uint32_t)(next & 0x3F);
    }

    // The lead byte alone cannot rule these out, so the decoded value is what decides.
    if (length == 3 && (code_point < 0x800 || (code_point >= 0xD800 && code_point <= 0xDFFF)))
    {
        return 0;
    }

    if (length == 4 && (code_point < 0x10000 || code_point > 0x10FFFF))
    {
        return 0;
    }

    return length;
}

// Only walks past the string, leaving the quotes and escapes in the token for the value conversion
// to deal with. Escapes are checked for shape here so the conversion can trust what it scans.
// '*escaped' is set when the string holds an escape, which is what lets a caller skip decoding.
static bool skip_string(ff_json_tokenizer* tokenizer, char* ch, bool* escaped)
{
    FF_CHECK_RET_VAL(*ch == '\"', false);
    *escaped = false;
    *ch = next_char(tokenizer);

    while (true)
    {
        // Plain ASCII is almost all of every real string, so it is walked without going back
        // through the per character helpers.
        const char* run = tokenizer->pos;

        while (run < tokenizer->end && (uint8_t)*run >= ' ' && (uint8_t)*run < 0x80 &&
            *run != '\"' && *run != '\\')
        {
            run++;
        }

        tokenizer->pos = run;
        *ch = current_char(tokenizer);

        if (*ch == '\"')
        {
            tokenizer->pos++;
            break;
        }
        else if (*ch == '\\')
        {
            *escaped = true;
            *ch = next_char(tokenizer);

            switch (*ch)
            {
                case '\"':
                case '\\':
                case '/':
                case 'b':
                case 'f':
                case 'n':
                case 'r':
                case 't':
                    *ch = next_char(tokenizer);
                    break;

                case 'u':
                    FF_CHECK_RET_VAL(tokenizer->end - tokenizer->pos >= 5, false);
                    FF_CHECK_RET_VAL(
                        is_json_hex_digit(tokenizer->pos[1]) &&
                        is_json_hex_digit(tokenizer->pos[2]) &&
                        is_json_hex_digit(tokenizer->pos[3]) &&
                        is_json_hex_digit(tokenizer->pos[4]), false);

                    tokenizer->pos += 5;
                    *ch = current_char(tokenizer);
                    break;

                default:
                    // Includes '\0', so an escape at the end of the text is an error, not a loop.
                    return false;
            }
        }
        else if ((unsigned char)*ch < 0x80)
        {
            // A control character, or '\0' for an unterminated string: both are errors rather than
            // running off the end.
            return false;
        }
        else
        {
            // Checked here rather than left to the caller, so a string token is always known to be
            // valid UTF-8 and nothing downstream has to guess.
            size_t length = utf8_sequence_length(tokenizer->pos, tokenizer->end);
            FF_CHECK_RET_VAL(length, false);

            tokenizer->pos += length;
            *ch = current_char(tokenizer);
        }
    }

    return true;
}

static char skip_spaces_and_comments(ff_json_tokenizer* tokenizer)
{
    char ch = current_char(tokenizer);

    while (true)
    {
        if (is_json_space(ch))
        {
            ch = next_char(tokenizer);
        }
        else if (ch == '/' && peek_next_char(tokenizer) == '/')
        {
            tokenizer->pos++;
            ch = next_char(tokenizer);

            while (ch && ch != '\r' && ch != '\n')
            {
                ch = next_char(tokenizer);
            }
        }
        else if (ch == '/' && peek_next_char(tokenizer) == '*')
        {
            const char* start = tokenizer->pos++;
            ch = next_char(tokenizer);

            while (ch && (ch != '*' || peek_next_char(tokenizer) != '/'))
            {
                ch = next_char(tokenizer);
            }

            if (!ch)
            {
                // Unterminated, so rewind and let '/' be tokenized as the error it is.
                tokenizer->pos = start;
                return '/';
            }

            tokenizer->pos++;
            ch = next_char(tokenizer);
        }
        else
        {
            break;
        }
    }

    return ch;
}

void ff_json_tokenizer_init(ff_json_tokenizer* tokenizer, ff_string_view text)
{
    static const char empty_text[] = "";
    tokenizer->pos = text.data ? text.data : empty_text;
    tokenizer->end = tokenizer->pos + (text.data ? text.count : 0);
}

ff_json_token ff_json_tokenizer_next(ff_json_tokenizer* tokenizer)
{
    char ch = skip_spaces_and_comments(tokenizer);
    ff_json_token_type type = ff_json_token_type_error;
    const char* start = tokenizer->pos;
    bool escaped = false;

    switch (ch)
    {
        case '\0':
            if (tokenizer->pos >= tokenizer->end)
            {
                type = ff_json_token_type_none;
            }
            else
            {
                tokenizer->pos++;
            }
            break;

        case 't':
            if (skip_identifier(tokenizer, &ch) && tokenizer->pos - start == 4 &&
                start[1] == 'r' && start[2] == 'u' && start[3] == 'e')
            {
                type = ff_json_token_type_true;
            }
            break;

        case 'f':
            if (skip_identifier(tokenizer, &ch) && tokenizer->pos - start == 5 &&
                start[1] == 'a' && start[2] == 'l' && start[3] == 's' && start[4] == 'e')
            {
                type = ff_json_token_type_false;
            }
            break;

        case 'n':
            if (skip_identifier(tokenizer, &ch) && tokenizer->pos - start == 4 &&
                start[1] == 'u' && start[2] == 'l' && start[3] == 'l')
            {
                type = ff_json_token_type_null;
            }
            break;

        case '\"':
            if (skip_string(tokenizer, &ch, &escaped))
            {
                type = ff_json_token_type_string;
            }
            break;

        case ',':
            tokenizer->pos++;
            type = ff_json_token_type_comma;
            break;

        case ':':
            tokenizer->pos++;
            type = ff_json_token_type_colon;
            break;

        case '{':
            tokenizer->pos++;
            type = ff_json_token_type_open_curly;
            break;

        case '}':
            tokenizer->pos++;
            type = ff_json_token_type_close_curly;
            break;

        case '[':
            tokenizer->pos++;
            type = ff_json_token_type_open_bracket;
            break;

        case ']':
            tokenizer->pos++;
            type = ff_json_token_type_close_bracket;
            break;

        case '-':
        case '0':
        case '1':
        case '2':
        case '3':
        case '4':
        case '5':
        case '6':
        case '7':
        case '8':
        case '9':
            if (skip_number(tokenizer, &ch))
            {
                type = ff_json_token_type_number;
            }
            break;

        default:
            // An error token must still consume something, or the caller would spin forever.
            tokenizer->pos++;
            break;
    }

    return (ff_json_token)
    {
        .text =
        {
            .data = start,
            .count = (size_t)(tokenizer->pos - start),
        },
        .type = type,
        .escaped = escaped,
    };
}

bool ff_json_token_get_bool(const ff_json_token* token)
{
    return token && token->type == ff_json_token_type_true;
}

bool ff_json_token_get_int(const ff_json_token* token, int64_t* value)
{
    FF_CHECK_RET_VAL(token && token->type == ff_json_token_type_number && token->text.data && token->text.count && value, false);

    ff_string_view text = token->text;
    bool negative = text.data[0] == '-';
    size_t index = negative ? 1 : 0;
    uint64_t magnitude = 0;
    uint64_t limit = negative ? (uint64_t)INT64_MAX + 1 : (uint64_t)INT64_MAX;
    FF_CHECK_RET_VAL(index < text.count, false);

    for (; index < text.count; index++)
    {
        char ch = text.data[index];
        FF_CHECK_RET_VAL(is_json_digit(ch), false);
        uint64_t digit = (uint64_t)(ch - '0');
        FF_CHECK_RET_VAL(magnitude <= (limit - digit) / 10, false);
        magnitude = magnitude * 10 + digit;
    }

    *value = negative && magnitude == (uint64_t)INT64_MAX + 1
        ? INT64_MIN
        : (negative ? -(int64_t)magnitude : (int64_t)magnitude);

    return true;
}

bool ff_json_token_get_double(const ff_json_token* token, double* value)
{
    FF_CHECK_RET_VAL(token && token->type == ff_json_token_type_number && token->text.data && token->text.count && value, false);

    _locale_t locale = json_c_numeric_locale();
    FF_CHECK_RET_VAL(locale, false);

    double parsed = 0;
    int converted = _snscanf_l(token->text.data, token->text.count, "%lf", locale, &parsed);
    FF_CHECK_RET_VAL(converted == 1, false);
    FF_CHECK_RET_VAL(isfinite(parsed), false);
    *value = parsed;
    return true;
}

static uint32_t hex_digit_value(char ch)
{
    if (ch >= '0' && ch <= '9')
    {
        return (uint32_t)(ch - '0');
    }

    return (uint32_t)((ch | 0x20) - 'a') + 10;
}

// Writes 'code_point' as UTF-8 and returns the byte count. Never more than 3 bytes, because a
// single \uXXXX escape cannot exceed 0xFFFF.
static size_t write_utf8(char* dest, uint32_t code_point)
{
    if (code_point < 0x80)
    {
        dest[0] = (char)code_point;
        return 1;
    }

    if (code_point < 0x800)
    {
        dest[0] = (char)(0xC0 | (code_point >> 6));
        dest[1] = (char)(0x80 | (code_point & 0x3F));
        return 2;
    }

    dest[0] = (char)(0xE0 | (code_point >> 12));
    dest[1] = (char)(0x80 | ((code_point >> 6) & 0x3F));
    dest[2] = (char)(0x80 | (code_point & 0x3F));
    return 3;
}

static bool json_string_buffer_size(const ff_json_token* token, size_t* size)
{
    FF_CHECK_RET_VAL(token && token->type == ff_json_token_type_string && token->text.data && token->text.count >= 2, false);
    *size = token->escaped ? token->text.count - 2 : 0;
    return true;
}

size_t ff_json_token_get_buffer_size(const ff_json_token* token)
{
    size_t size = 0;
    FF_CHECK_RET_VAL(json_string_buffer_size(token, &size), 0);
    return size;
}

ff_string_view ff_json_token_get_string(const ff_json_token* token, char* buffer, size_t buffer_size)
{
    ff_string_view result = { 0 };
    size_t required_size = 0;
    FF_CHECK_RET_VAL(json_string_buffer_size(token, &required_size), result);

    ff_string_view text = token->text;
    if (!buffer)
    {
        FF_CHECK_RET_VAL(!token->escaped, result);
        return (ff_string_view)
        {
            .data = text.data + 1,
            .count = text.count - 2,
        };
    }

    FF_CHECK_RET_VAL(buffer_size >= (token->escaped ? required_size : text.count - 2), result);
    const char* cur = text.data + 1;
    const char* end = text.data + text.count - 1;
    char* dest = buffer;
    size_t count = 0;

    while (cur < end)
    {
        if (*cur != '\\')
        {
            dest[count++] = *cur++;
            continue;
        }

        switch (cur[1])
        {
            case '\"': dest[count++] = '\"'; break;
            case '\\': dest[count++] = '\\'; break;
            case '/': dest[count++] = '/'; break;
            case 'b': dest[count++] = '\b'; break;
            case 'f': dest[count++] = '\f'; break;
            case 'n': dest[count++] = '\n'; break;
            case 'r': dest[count++] = '\r'; break;
            case 't': dest[count++] = '\t'; break;

            case 'u':
                {
                    uint32_t code_point =
                        (hex_digit_value(cur[2]) << 12) |
                        (hex_digit_value(cur[3]) << 8) |
                        (hex_digit_value(cur[4]) << 4) |
                        hex_digit_value(cur[5]);

                    // A lone surrogate is not encodable, so it becomes the replacement character
                    // rather than producing bytes no UTF-8 reader would accept.
                    if (code_point >= 0xD800 && code_point <= 0xDBFF &&
                        end - cur >= 12 && cur[6] == '\\' && cur[7] == 'u')
                    {
                        uint32_t low =
                            (hex_digit_value(cur[8]) << 12) |
                            (hex_digit_value(cur[9]) << 8) |
                            (hex_digit_value(cur[10]) << 4) |
                            hex_digit_value(cur[11]);

                        if (low >= 0xDC00 && low <= 0xDFFF)
                        {
                            code_point = 0x10000 + ((code_point - 0xD800) << 10) + (low - 0xDC00);

                            dest[count++] = (char)(0xF0 | (code_point >> 18));
                            dest[count++] = (char)(0x80 | ((code_point >> 12) & 0x3F));
                            dest[count++] = (char)(0x80 | ((code_point >> 6) & 0x3F));
                            dest[count++] = (char)(0x80 | (code_point & 0x3F));

                            cur += 12;
                            continue;
                        }
                    }

                    if (code_point >= 0xD800 && code_point <= 0xDFFF)
                    {
                        code_point = 0xFFFD;
                    }

                    count += write_utf8(dest + count, code_point);
                    cur += 6;
                }
                continue;

            default:
                return result;
        }

        cur += 2;
    }

    return (ff_string_view)
    {
        .data = dest,
        .count = count,
    };
}
