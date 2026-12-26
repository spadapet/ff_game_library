#include "pch.h"
#include "base/hash.h"
#include "data/json_tokenizer.h"

#define MAX_FILE_PATH 32768

typedef struct hash_entry
{
    char* name;
    ff_string_view key;
    uint64_t hash;
} hash_entry;

static void free_entries(hash_entry* entries, size_t count)
{
    for (size_t i = 0; i < count; i++)
    {
        free(entries[i].name);
        free((void*)entries[i].key.data);
    }
    free(entries);
}

static bool read_input(const wchar_t* path, char** result, size_t* result_size)
{
    FILE* file = NULL;
    if (_wfopen_s(&file, path, L"rb") || !file)
    {
        fwprintf(stderr, L"Cannot open input: %ls\n", path);
        return false;
    }

    bool ok = false;
    char* data = NULL;
    if (_fseeki64(file, 0, SEEK_END) == 0)
    {
        const __int64 size = _ftelli64(file);
        if (size >= 0 && size <= INT_MAX && _fseeki64(file, 0, SEEK_SET) == 0)
        {
            data = malloc((size_t)size + 1);
            if (data && fread(data, 1, (size_t)size, file) == (size_t)size && !ferror(file))
            {
                data[size] = 0;
                *result = data;
                *result_size = (size_t)size;
                ok = true;
            }
        }
    }

    if (fclose(file) != 0)
    {
        ok = false;
    }

    if (!ok)
    {
        free(data);
        fwprintf(stderr, L"Cannot read input: %ls\n", path);
    }

    return ok;
}

static bool parse_entries(char* data, size_t size, hash_entry** entries_out, size_t* count_out)
{
    hash_entry* entries = NULL;
    size_t count = 0;
    size_t capacity = 0;
    bool ok = false;

    if (memchr(data, 0, size) || (size && !MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, data, (int)size, NULL, 0)))
    {
        fprintf(stderr, "Input must be valid UTF-8 without NUL bytes\n");
        return false;
    }

    size_t offset = size >= 3 && memcmp(data, "\xEF\xBB\xBF", 3) == 0 ? 3 : 0;
    ff_json_tokenizer tokenizer;
    ff_json_tokenizer_init(&tokenizer, (ff_string_view){ .data = data + offset, .count = size - offset });
    ff_json_token token = ff_json_tokenizer_next(&tokenizer);
    if (token.type != ff_json_token_type_open_curly)
    {
        goto invalid;
    }

    token = ff_json_tokenizer_next(&tokenizer);
    while (token.type != ff_json_token_type_close_curly)
    {
        if (token.type != ff_json_token_type_string)
        {
            goto invalid;
        }

        size_t key_capacity = token.text.count - 2;
        char* key_data = malloc(key_capacity ? key_capacity : 1);
        if (!key_data)
        {
            fprintf(stderr, "Cannot allocate key\n");
            goto done;
        }
        ff_string_view key = ff_json_token_get_string(&token, key_data, key_capacity);
        char* name = malloc(key.count + 1);
        if (!key.data || !name)
        {
            free(key_data);
            free(name);
            fprintf(stderr, "Cannot decode key or allocate ID\n");
            goto done;
        }
        for (size_t i = 0; i < key.count; i++)
        {
            unsigned char ch = (unsigned char)key.data[i];
            name[i] = ch >= 'a' && ch <= 'z' ? (char)(ch - 'a' + 'A') :
                ((ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') ? (char)ch : '_');
        }
        name[key.count] = 0;
        uint64_t hash = ff_hash_string(key);
        for (size_t i = 0; i < count; i++)
        {
            if (entries[i].hash == hash)
            {
                fprintf(stderr, entries[i].key.count == key.count && !memcmp(entries[i].key.data, key.data, key.count)
                    ? "Duplicate JSON key for FF_ID_%s\n" : "Hash collision for FF_ID_%s\n", name);
                free(name);
                free(key_data);
                goto done;
            }
            if (!strcmp(entries[i].name, name))
            {
                fprintf(stderr, "Generated ID collision: FF_ID_%s\n", name);
                free(name);
                free(key_data);
                goto done;
            }
        }
        if (count == capacity)
        {
            if (capacity > SIZE_MAX / 2 / sizeof(*entries))
            {
                fprintf(stderr, "Too many IDs\n");
                free(name);
                free(key_data);
                goto done;
            }
            size_t new_capacity = capacity ? capacity * 2 : 16;
            hash_entry* grown = realloc(entries, new_capacity * sizeof(*entries));
            if (!grown)
            {
                fprintf(stderr, "Cannot allocate ID list\n");
                free(name);
                free(key_data);
                goto done;
            }
            entries = grown;
            capacity = new_capacity;
        }
        entries[count++] = (hash_entry){ .name = name, .key = key, .hash = hash };

        token = ff_json_tokenizer_next(&tokenizer);
        if (token.type != ff_json_token_type_colon)
        {
            goto invalid;
        }
        token = ff_json_tokenizer_next(&tokenizer);
        if (token.type != ff_json_token_type_string)
        {
            goto invalid;
        }
        token = ff_json_tokenizer_next(&tokenizer);
        if (token.type == ff_json_token_type_comma)
        {
            token = ff_json_tokenizer_next(&tokenizer);
            if (token.type == ff_json_token_type_close_curly)
            {
                goto invalid;
            }
        }
        else if (token.type != ff_json_token_type_close_curly)
        {
            goto invalid;
        }
    }

    token = ff_json_tokenizer_next(&tokenizer);
    if (token.type != ff_json_token_type_none)
    {
        goto invalid;
    }
    ok = true;
    goto done;

invalid:
    fprintf(stderr, "Expected a JSON object of string keys and values at byte %zu\n", (size_t)(token.text.data - data));
done:
    if (!ok)
    {
        free_entries(entries, count);
        return false;
    }
    *entries_out = entries;
    *count_out = count;
    return true;
}

static bool write_output(const wchar_t* input, const wchar_t* output, const hash_entry* entries, size_t count)
{
    wchar_t input_path[MAX_FILE_PATH];
    wchar_t output_path[MAX_FILE_PATH];
    wchar_t* filename = NULL;
    const DWORD input_length = GetFullPathNameW(input, MAX_FILE_PATH, input_path, NULL);
    const DWORD output_length = GetFullPathNameW(output, MAX_FILE_PATH, output_path, &filename);
    if (!input_length || input_length >= MAX_FILE_PATH || !output_length || output_length >= MAX_FILE_PATH ||
        !filename || _wcsicmp(input_path, output_path) == 0)
    {
        fwprintf(stderr, L"Invalid or identical input/output path: %ls\n", output);
        return false;
    }

    wchar_t directory[MAX_FILE_PATH];
    const size_t directory_length = (size_t)(filename - output_path);
    memcpy(directory, output_path, directory_length * sizeof(wchar_t));
    directory[directory_length] = 0;
    wchar_t temporary[MAX_PATH];
    if (!GetTempFileNameW(directory, L"ffh", 0, temporary))
    {
        fwprintf(stderr, L"Cannot create temporary output for: %ls\n", output);
        return false;
    }

    FILE* file = NULL;
    bool ok = !_wfopen_s(&file, temporary, L"wb") && file;
    if (ok)
    {
        ok = fprintf(file, "#pragma once\n\n#include <stdint.h>\n\n") >= 0;
        for (size_t i = 0; ok && i < count; i++)
        {
            ok = fprintf(file, "#define FF_ID_%s UINT64_C(0x%016llx)\n", entries[i].name,
                (unsigned long long)entries[i].hash) >= 0;
        }
        if (fclose(file) != 0)
        {
            ok = false;
        }
    }
    if (ok)
    {
        ok = MoveFileExW(temporary, output_path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
    }
    if (!ok)
    {
        DeleteFileW(temporary);
        fwprintf(stderr, L"Cannot write output: %ls\n", output);
    }
    return ok;
}

int wmain(int argc, wchar_t** argv)
{
    if (argc != 3)
    {
        fwprintf(stderr, L"Usage: ff.hash.build <input.json> <output.h>\n");
        return 1;
    }
    const wchar_t* extension = wcsrchr(argv[1], L'.');
    if (!extension || _wcsicmp(extension, L".json"))
    {
        fwprintf(stderr, L"Input must have a .json extension: %ls\n", argv[1]);
        return 1;
    }

    char* data = NULL;
    size_t size = 0;
    hash_entry* entries = NULL;
    size_t count = 0;
    const bool ok = read_input(argv[1], &data, &size) &&
        parse_entries(data, size, &entries, &count) && write_output(argv[1], argv[2], entries, count);
    free_entries(entries, count);
    free(data);
    return ok ? 0 : 1;
}
