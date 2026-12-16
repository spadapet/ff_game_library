#include "pch.h"
#include "base/hash.h"
#include <errno.h>
#include <limits.h>

#define MAX_FILE_PATH 32768

typedef struct hash_entry
{
	const char* name;
	const char* text;
	size_t text_size;
	uint64_t hash;
} hash_entry;

static bool identifier_valid(const char* name)
{
	if (*name < 'A' || *name > 'Z')
	{
		return false;
	}

	for (name++; *name; name++)
	{
		if ((*name < 'A' || *name > 'Z') && (*name < '0' || *name > '9') && *name != '_')
		{
			return false;
		}
	}

	return true;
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
	size_t line_number = 0;
	size_t offset = 0;
	bool ok = true;

	if (memchr(data, 0, size) || (size && !MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, data, (int)size, NULL, 0)))
	{
		fprintf(stderr, "Input must be valid UTF-8 without NUL bytes\n");
		return false;
	}

	if (size >= 3 && memcmp(data, "\xEF\xBB\xBF", 3) == 0)
	{
		offset = 3;
	}

	while (offset < size)
	{
		line_number++;
		char* line = data + offset;
		char* end = memchr(line, '\n', size - offset);
		const size_t next = end ? (size_t)(end - data) + 1 : size;
		if (!end)
		{
			end = data + size;
		}
		else if (end > line && end[-1] == '\r')
		{
			end--;
		}
		*end = 0;
		offset = next;
		if (end == line)
		{
			continue;
		}

		char* separator = strchr(line, ' ');
		if (!separator)
		{
			fprintf(stderr, "Line %zu: expected ID, space, and string\n", line_number);
			ok = false;
			break;
		}

		*separator = 0;
		const char* text = separator + 1;
		const size_t text_size = (size_t)(end - text);
		if (!identifier_valid(line))
		{
			fprintf(stderr, "Line %zu: invalid ID '%s'\n", line_number, line);
			ok = false;
			break;
		}

		const uint64_t hash = ff_hash_string((ff_string_view){ .data = text, .count = text_size });
		for (size_t i = 0; i < count; i++)
		{
			if (!strcmp(entries[i].name, line))
			{
				fprintf(stderr, "Line %zu: duplicate ID '%s'\n", line_number, line);
				ok = false;
				break;
			}
			if (entries[i].hash == hash && (entries[i].text_size != text_size || memcmp(entries[i].text, text, text_size)))
			{
				fprintf(stderr, "Line %zu: hash collision between '%s' and '%s'\n", line_number, entries[i].name, line);
				ok = false;
				break;
			}
		}
		if (!ok)
		{
			break;
		}

		if (count == capacity)
		{
			if (capacity > SIZE_MAX / 2 / sizeof(*entries))
			{
				fprintf(stderr, "Too many IDs\n");
				ok = false;
				break;
			}
			const size_t new_capacity = capacity ? capacity * 2 : 16;
			hash_entry* grown = realloc(entries, new_capacity * sizeof(*entries));
			if (!grown)
			{
				fprintf(stderr, "Cannot allocate ID list\n");
				ok = false;
				break;
			}
			entries = grown;
			capacity = new_capacity;
		}
		entries[count++] = (hash_entry){ .name = line, .text = text, .text_size = text_size, .hash = hash };
	}

	if (!ok)
	{
		free(entries);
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
		fwprintf(stderr, L"Usage: ff.hash.build <input.txt> <output.h>\n");
		return 1;
	}

	char* data = NULL;
	size_t size = 0;
	hash_entry* entries = NULL;
	size_t count = 0;
	const bool ok = read_input(argv[1], &data, &size) &&
		parse_entries(data, size, &entries, &count) && write_output(argv[1], argv[2], entries, count);
	free(entries);
	free(data);
	return ok ? 0 : 1;
}
