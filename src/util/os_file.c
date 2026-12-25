/*
 * Copyright 2019 Intel Corporation
 * SPDX-License-Identifier: MIT
 */

#include "util/os_file.h"
#include "util/detect_os.h"
#include "util/detect.h"
#include "util/u_call_once.h"
#include "util/u_string.h"
#include "util/u_memory.h"
#include "util/rand_xor.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

#include <fcntl.h>
#include <sys/stat.h>

#if DETECT_OS_WINDOWS
#include <windows.h>
#include <direct.h>
#include <io.h>
#define fdopen _fdopen
#define close _close
#define dup _dup
#define read _read
#define O_CREAT _O_CREAT
#define O_EXCL _O_EXCL
#define O_WRONLY _O_WRONLY
#define O_RDWR _O_RDWR
#else
#include <unistd.h>
#ifndef F_DUPFD_CLOEXEC
#define F_DUPFD_CLOEXEC 1030
#endif
#ifndef F_DUPFD_QUERY
#define F_DUPFD_QUERY 1027
#endif
#ifndef O_BINARY
/* POSIX doesn't differentiate between text and binary files. */
#define O_BINARY 0
#endif
#endif

int
os_open(const char *filename, int flags, int mode)
{
#if DETECT_OS_WINDOWS
   wchar_t *filename_wide = strdup_utf8_wstr(filename);
   if (!filename_wide) {
      errno = EILSEQ;
      return -1;
   }

   int fd = _wopen(filename_wide, flags | O_BINARY, mode);
   FREE(filename_wide);

   return fd;
#else
   return open(filename, flags, mode);
#endif
}

int
os_close(int fd)
{
   return close(fd);
}

int
os_mkostemps(char *template, int suffix_len, int flags)
{
#ifndef HAVE_MKOSTEMPS
   size_t len = strlen(template);
   if (suffix_len < 0 || (size_t)suffix_len + 6 > len) {
      errno = EINVAL;
      return -1;
   }

   char *six_x = template + len - suffix_len - 6;
   if (memcmp(six_x, "XXXXXX", 6)) {
       errno = EINVAL;
       return -1;
   }

   uint64_t seed[2];
   s_rand_xorshift128plus(seed, true);

   for (unsigned attempt = 0; attempt < 1000; attempt++) {
      uint64_t value = rand_xorshift128plus(seed);

      /* Have to use a buffer here, because snprintf() always zero-terminates. */
      char hex[7];
      snprintf(hex, sizeof(hex), "%06llx", value >> 40);
      memcpy(six_x, hex, 6);

      int fd = os_open(template, flags | O_RDWR | O_CREAT | O_EXCL, 0600);
      if (fd >= 0)
         return fd;
      if (errno != EEXIST)
         return -1;
   }

   errno = EEXIST;
   return -1;
#else
   return mkostemps(template, suffix_len, flags);
#endif
}

FILE *
os_file_create_unique(const char *filename, int filemode)
{
   int fd = os_open(filename, O_CREAT | O_EXCL | O_WRONLY | O_BINARY, filemode);
   if (fd == -1)
      return NULL;
   return fdopen(fd, "wb");
}

FILE *
os_fopen(const char *filename, const char *mode)
{
#if DETECT_OS_WINDOWS
   wchar_t *filename_wide = strdup_utf8_wstr(filename);
   wchar_t *mode_wide;
   if (strchr(mode, 'b')) {
      mode_wide = strdup_utf8_wstr(mode);
   } else {
      char mode_binary[32] = {};
      size_t mode_length = strlen(mode);
      if (mode_length > sizeof(mode_binary) - 1)
         return NULL;

      /* Appending 'b' at the end is always valid. */
      strncpy(mode_binary, mode, sizeof(mode_binary));
      mode_binary[mode_length] = 'b';

      mode_wide = strdup_utf8_wstr(mode_binary);
   }

   FILE *file = NULL;
   if (filename_wide && mode_wide)
      file = _wfopen(filename_wide, mode_wide);

   FREE(filename_wide);
   FREE(mode_wide);

   return file;
#else
   return fopen(filename, mode);
#endif
}

#if DETECT_OS_WINDOWS
int
os_dupfd_cloexec(int fd)
{
   /*
    * On Windows child processes don't inherit handles by default:
    * https://devblogs.microsoft.com/oldnewthing/20111216-00/?p=8873
    */
   return dup(fd);
}
#else
int
os_dupfd_cloexec(int fd)
{
   int minfd = 3;
   int newfd = fcntl(fd, F_DUPFD_CLOEXEC, minfd);

   if (newfd >= 0)
      return newfd;

   if (errno != EINVAL)
      return -1;

   newfd = fcntl(fd, F_DUPFD, minfd);

   if (newfd < 0)
      return -1;

   long flags = fcntl(newfd, F_GETFD);
   if (flags == -1) {
      close(newfd);
      return -1;
   }

   if (fcntl(newfd, F_SETFD, flags | FD_CLOEXEC) == -1) {
      close(newfd);
      return -1;
   }

   return newfd;
}
#endif

#include <fcntl.h>
#include <sys/stat.h>

#if DETECT_OS_WINDOWS
typedef ptrdiff_t ssize_t;
#endif

static ssize_t
readN(int fd, char *buf, size_t len)
{
   /* err was initially set to -ENODATA but in some BSD systems
    * ENODATA is not defined and ENOATTR is used instead.
    * As err is not returned by any function it can be initialized
    * to -EFAULT that exists everywhere.
    */
   int err = -EFAULT;
   size_t total = 0;
   do {
      ssize_t ret = read(fd, buf + total, len - total);

      if (ret < 0)
         ret = -errno;

      if (ret == -EINTR || ret == -EAGAIN)
         continue;

      if (ret <= 0) {
         err = ret;
         break;
      }

      total += ret;
   } while (total != len);

   return total ? (ssize_t)total : err;
}

char *
os_read_file(const char *filename, size_t *size)
{
   /* Note that this also serves as a slight margin to avoid a 2x grow when
    * the file is just a few bytes larger when we read it than when we
    * fstat'ed it.
    * The string's NULL terminator is also included in here.
    */
   size_t len = 64;

   int fd = os_open(filename, O_RDONLY | O_BINARY, 0);
   if (fd == -1) {
      /* errno set by open() */
      return NULL;
   }

   /* Pre-allocate a buffer at least the size of the file if we can read
    * that information.
    */
   struct stat stat;
   if (fstat(fd, &stat) == 0)
      len += stat.st_size;

   char *buf = malloc(len);
   if (!buf) {
      close(fd);
      errno = -ENOMEM;
      return NULL;
   }

   ssize_t actually_read;
   size_t offset = 0, remaining = len - 1;
   while ((actually_read = readN(fd, buf + offset, remaining)) == (ssize_t)remaining) {
      char *newbuf = realloc(buf, 2 * len);
      if (!newbuf) {
         free(buf);
         close(fd);
         errno = -ENOMEM;
         return NULL;
      }

      buf = newbuf;
      len *= 2;
      offset += actually_read;
      remaining = len - offset - 1;
   }

   close(fd);

   if (actually_read > 0)
      offset += actually_read;

   /* Final resize to actual size */
   len = offset + 1;
   char *newbuf = realloc(buf, len);
   if (!newbuf) {
      free(buf);
      errno = -ENOMEM;
      return NULL;
   }
   buf = newbuf;

   buf[offset] = '\0';

   if (size)
      *size = offset;

   return buf;
}

#if (DETECT_OS_LINUX || DETECT_OS_FREEBSD) && ALLOW_KCMP

#include <sys/syscall.h>
#include <unistd.h>

#if DETECT_OS_LINUX
/* copied from <linux/kcmp.h> */
#define KCMP_FILE 0
#endif

#elif DETECT_OS_LINUX
#include <sys/epoll.h>
#endif

#if DETECT_OS_DRAGONFLY || DETECT_OS_FREEBSD

#include "macros.h" /* ARRAY_SIZE */

#include <sys/sysctl.h>
#if DETECT_OS_DRAGONFLY
#include <sys/kinfo.h>
typedef void *kvaddr_t;
#elif DETECT_OS_FREEBSD
#include <sys/file.h>
#define kinfo_file xfile
#define f_pid xf_pid
#define f_fd xf_fd
#define f_file xf_file
#endif

#endif /* DETECT_OS_DRAGONFLY || DETECT_OS_FREEBSD */

int
os_same_file_description(int fd1, int fd2)
{
#ifdef SYS_kcmp
   pid_t pid = getpid();
#endif

   /* Same file descriptor trivially implies same file description */
   if (fd1 == fd2)
      return 0;

#if DETECT_OS_LINUX
   /* Use F_DUPFD_QUERY if available. */
   int r = fcntl(fd1, F_DUPFD_QUERY, fd2);

   if (r < 0) {
      if (errno == EBADF)
         return 1;
   } else {
      return r == 1 ? 0 : 1;
   }
#endif

#ifdef SYS_kcmp
   return syscall(SYS_kcmp, pid, pid, KCMP_FILE, fd1, fd2);
#elif DETECT_OS_DRAGONFLY || DETECT_OS_FREEBSD
   int mib[] = { CTL_KERN, KERN_FILE };
   size_t len;
   if (sysctl(mib, ARRAY_SIZE(mib), NULL, &len, NULL, 0))
      return -1;
   struct kinfo_file *kf = malloc(len);
   if (sysctl(mib, ARRAY_SIZE(mib), kf, &len, NULL, 0))
      return -1;

   size_t count = len / sizeof(*kf);
   pid_t pid = getpid();
   kvaddr_t fd1_kfile = 0, fd2_kfile = 0;
   for (size_t i = 0; i < count; i++) {
      if (pid != kf[i].f_pid)
          continue;
      if (fd1 == kf[i].f_fd)
          fd1_kfile = kf[i].f_file;
      if (fd2 == kf[i].f_fd)
          fd2_kfile = kf[i].f_file;
   }
   free(kf);

   if (fd1_kfile == 0 || fd2_kfile == 0)
      return -1;

   return (fd1_kfile < fd2_kfile) | ((fd1_kfile > fd2_kfile) << 1);
#elif DETECT_OS_LINUX
   int efd = epoll_create1(EPOLL_CLOEXEC);
   if (efd < 0)
      return -1;

   struct epoll_event evt = {0};
   /* Get a new file descriptor number for fd1. */
   int tmp = os_dupfd_cloexec(fd1);
   /* Add it to evt. */
   r = epoll_ctl(efd, EPOLL_CTL_ADD, tmp, &evt);
   if (r)
      goto error;

   /* Now use dup2 to get tmp to point to fd2's file description. */
   r = dup2(fd2, tmp);
   if (r < 0)
      goto error;

   /* Last step: add tmp again to evt. Given that we're adding the
    * same file description as fd2 (thanks to dup2), it will fail with
    * EEXIST if fd1 and fd2 both point to the same file description.
    */
   r = epoll_ctl(efd, EPOLL_CTL_ADD, tmp, &evt);
   if (r) {
      if (errno == EEXIST)
         r = 0;
      else
         r = -1;
   } else {
      r = 1;
   }

error:
   close(tmp);
   close(efd);

   return r;
#else
   /* Otherwise we can't tell */
   return -1;
#endif
}


int
os_mkdir(const char *pathname, int mode)
{
#if DETECT_OS_WINDOWS
   wchar_t *pathname_wide = strdup_utf8_wstr(pathname);
   if (!pathname_wide) {
      errno = EILSEQ;
      return -1;
   }

   int ret = _wmkdir(pathname_wide);
   FREE(pathname_wide);

   return ret;
#else
   return mkdir(pathname, mode);
#endif
}

char *
os_realpath(const char *path)
{
#if DETECT_OS_WINDOWS
   /* POSIX realpath returns NULL in these instances automatically. */
   if (!path || !*path) {
      return NULL;
   }

   wchar_t *path_wide = strdup_utf8_wstr(path);
   if (!path_wide)
      return NULL;

   wchar_t *resolved_wide = _wfullpath(NULL, path_wide, 0);
   FREE(path_wide);

   /* _wfullpath doesn't actually check if path exists on disk. */
   char *resolved = NULL;
   if (resolved_wide && !_waccess(resolved_wide, 0))
      resolved = strdup_wstr_utf8(resolved_wide);

   FREE(resolved_wide);
   return resolved;
#else
   return realpath(path, NULL);
#endif
}

long
os_name_max(const char *path)
{
#if DETECT_OS_WINDOWS
   return 255;
#else
   return pathconf(path, _PC_NAME_MAX);
#endif
}

static char *tmp_dir_path;

static void
init_tmp_dir_path(void)
{
#if DETECT_OS_WINDOWS
   wchar_t tmp_dir_path_wide[MAX_PATH + 1]; /* +1 for trailing backslash. */
   GetTempPathW(MAX_PATH + 1, tmp_dir_path_wide);

   tmp_dir_path = strdup_wstr_utf8(tmp_dir_path_wide);

   size_t length = strlen(tmp_dir_path);
   for (size_t i = 0; i < length; i++)
      if (tmp_dir_path[i] == '\\')
         tmp_dir_path[i] = '/';
#else
   const char *env_tmpdir = os_get_option_secure("TMPDIR");
   if (env_tmpdir && env_tmpdir[0])
      tmp_dir_path = strdup(env_tmpdir);
   else
      tmp_dir_path = strdup("/tmp");

   size_t length = strlen(tmp_dir_path);
#endif

   /* Remove trailing slashes. */
   while (length > 0 && tmp_dir_path[--length] == '/')
      tmp_dir_path[length] = 0;
}

const char *
os_get_temp_dir(void)
{
   static util_once_flag once = UTIL_ONCE_FLAG_INIT;
   util_call_once(&once, init_tmp_dir_path);
   return tmp_dir_path;
}

