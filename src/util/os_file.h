/*
 * Copyright 2019 Intel Corporation
 * SPDX-License-Identifier: MIT
 *
 * File operations helpers
 */

#ifndef _OS_FILE_H_
#define _OS_FILE_H_

#include <stdbool.h>
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Use these two functions in place of open() and fopen() if you need Windows
 * compatibility as they handle non-ASCII UTF-8 paths properly.  Files are
 * always opened in binary mode, even that's not specified in 'flags' or
 * the 'mode' string.
 *
 * Close the descriptor with os_close().
 */
int
os_open(const char *filename, int flags, int mode);

int
os_close(int fd);

FILE *
os_fopen(const char *filename, const char *mode);

/*
 * Create a new file and opens it for writing-only in binary mode.
 * If the given filename already exists, nothing is done and NULL is returned.
 * `errno` gets set to the failure reason; if that is not EEXIST, the caller
 * might want to do something other than trying again.
 */
FILE *
os_file_create_unique(const char *filename, int filemode);

/*
 * Calls mkostemps() if available and provides an implementation on top of
 * os_open() for operating systems that don't have it.
 *
 * Close the descriptor with os_close().
 */
int
os_mkostemps(char *template, int suffix_len, int flags);

/*
 * Duplicate a file descriptor, making sure not to keep it open after an exec*()
 */
int
os_dupfd_cloexec(int fd);

/*
 * Read a file.
 * Returns a char* that the caller must free(), or NULL and sets errno.
 * If size is not null and no error occurred it's set to the size of the
 * file.
 * Reads files as binary and includes a NUL terminator after the end of the
 * returned buffer.
 */
char *
os_read_file(const char *filename, size_t *size);

/*
 * Try to determine if two file descriptors reference the same file description
 *
 * Return values:
 * - 0:   They reference the same file description
 * - > 0: They do not reference the same file description
 * - < 0: Unable to determine whether they reference the same file description
 */
int
os_same_file_description(int fd1, int fd2);

/*
 * Make a directory.  The file permissions bitmask 'mode' may be ignored
 * (such as on Windows).
 * Return 0 for success, -1 on failure (setting errno).
*/
int
os_mkdir(const char *pathname, int mode);

/*
 * Resolve a pathname to its absolute path.
 * Returns a char* that the caller must free(), NULL on failure.
 */
char *
os_realpath(const char *path);

/*
 * Return the maximum filename length for the filesystem containing 'path'.
 */
long
os_name_max(const char *path);

/*
 * Return the directory where temporary files are stored.
 */
const char *
os_get_temp_dir(void);

#ifdef __cplusplus
}
#endif

#endif /* _OS_FILE_H_ */
