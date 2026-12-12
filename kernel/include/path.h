#ifndef PAVANOS_PATH_H
#define PAVANOS_PATH_H

#include <stdbool.h>
#include <stddef.h>

#define PATH_MAX_LEN 128

/*
 * Resolve a path against the current directory and write an absolute path.
 *
 * - Accepts '\' and '/' as separators, plus an optional "C:" drive prefix.
 * - Handles "." and "..", repeated separators and trailing separators.
 * - The result is upper case and always starts with '\'; the root is "\".
 * - Returns false when the result does not fit in out_size.
 */
bool path_resolve(const char *cwd, const char *path, char *out, size_t out_size);

#endif
