/*
 * Copyright 2019 Intel Corporation
 * SPDX-License-Identifier: MIT
 */

#include <stdint.h>
#include <errno.h>
#include <stdlib.h>

#include "util/os_file.h"
#include "util/detect_os.h"
#include "util/detect.h"

#if DETECT_OS_WINDOWS
#include <direct.h>
#include <io.h>
#include <windows.h>
#include <sys/stat.h>
#include <fcntl.h>
#define open _open
#define fdopen _fdopen
#define close _close
#define dup _dup
#define read _read
#define O_CREAT _O_CREAT
#define O_EXCL _O_EXCL
#define O_WRONLY _O_WRONLY
#define mkdir(dir, mode) _mkdir(dir)

/* Unlike flock(), Windows locks are mandatory. We circumvent this by
* locking one byte outside of the range of the file. This works because
* these locks are not restricted to file size range.
*/
static const uint64_t OS_FILE_LOCK_OFFSET = 1ULL << 62;
#else
#include <sys/file.h>
#include <unistd.h>
#include <sys/stat.h>
#include <fcntl.h>
#ifndef F_DUPFD_CLOEXEC
#define F_DUPFD_CLOEXEC 1030
#endif
#ifndef F_DUPFD_QUERY
#define F_DUPFD_QUERY 1027
#endif
#ifndef O_BINARY
/* Unix makes no distinction between text and binary files. */
#define O_BINARY 0
#endif
#endif

int
os_open_shared(const char *path, int oflag, bool create)
{
#if DETECT_OS_WINDOWS
   DWORD access = 0;
   if (oflag & O_RDWR)
      access = GENERIC_READ | GENERIC_WRITE;
   else if (oflag & O_WRONLY)
      access = GENERIC_WRITE;
   else
      access = GENERIC_READ;

   int flags = _O_BINARY;
   HANDLE handle;
   int fd;

   if (oflag & O_APPEND)
      flags |= _O_APPEND;

   handle = CreateFileA(path, access,
                        FILE_SHARE_READ | FILE_SHARE_WRITE |
                        FILE_SHARE_DELETE,
                        NULL, create ? OPEN_ALWAYS : OPEN_EXISTING,
                        FILE_ATTRIBUTE_NORMAL, NULL);
   if (handle == INVALID_HANDLE_VALUE) {
      DWORD err = GetLastError();
      if (err == ERROR_PATH_NOT_FOUND || err == ERROR_FILE_NOT_FOUND)
         errno = ENOENT;
      else
         errno = EACCES;

      return -1;
   }

   fd = _open_osfhandle((intptr_t)handle, flags);
   if (fd == -1)
      CloseHandle(handle);

   return fd;
#else
   return
       open(path, oflag | O_CLOEXEC | O_BINARY | (create ? O_CREAT : 0), 0644);
#endif
}

bool
os_file_lock(int fd, bool exclusive, bool wait)
{
#if DETECT_OS_WINDOWS
   OVERLAPPED overlapped = {};
   overlapped.Offset     = (DWORD) OS_FILE_LOCK_OFFSET;
   overlapped.OffsetHigh = (DWORD)(OS_FILE_LOCK_OFFSET >> 32);

   if (LockFileEx((HANDLE) _get_osfhandle(fd),
                  (exclusive ? LOCKFILE_EXCLUSIVE_LOCK : 0) |
                  (wait ? 0 : LOCKFILE_FAIL_IMMEDIATELY),
                  0, 1, 0, &overlapped))
      return true;

   errno = GetLastError() == ERROR_LOCK_VIOLATION ? EAGAIN : EACCES;
   return false;
#elif defined(HAVE_FLOCK)
   int ret;

   do {
      ret = flock(fd, (exclusive ? LOCK_EX : LOCK_SH) | (wait ? 0 : LOCK_NB));
   } while (ret < 0 && errno == EINTR);

   return ret == 0;
#else
   struct flock lock = {
      .l_start = 0,
      .l_len = 0,
      .l_type = exclusive ? F_WRLCK : F_RDLCK,
      .l_whence = SEEK_SET
   };

   return fcntl(fd, wait ? F_SETLKW : F_SETLK, &lock) == 0;
#endif
}

bool
os_file_unlock(int fd)
{
#if DETECT_OS_WINDOWS
   OVERLAPPED overlapped = {};
   overlapped.Offset     = (DWORD) OS_FILE_LOCK_OFFSET;
   overlapped.OffsetHigh = (DWORD)(OS_FILE_LOCK_OFFSET >> 32);

   return UnlockFileEx((HANDLE) _get_osfhandle(fd), 0, 1, 0, &overlapped);
#elif defined(HAVE_FLOCK)
   return flock(fd, LOCK_UN) == 0;
#else
   struct flock lock = {
      .l_start = 0,
      .l_len = 0,
      .l_type = F_UNLCK,
      .l_whence = SEEK_SET
   };

   return fcntl(fd, F_SETLK, &lock) == 0;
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

   int fd = open(filename, O_RDONLY | O_BINARY);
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
   return _mkdir(pathname);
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

   char *resolved = _fullpath(NULL, path, 0);
   /* _fullpath doesn't actually check the path exists on disk. */
   if (resolved && _access(resolved, 0) != 0) {
      free(resolved);
      return NULL;
   }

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
