// Files by descriptor, at any offset, the same on every host: POSIX's calls, and on Windows the C runtime's with what it
// lacks (pread, pwrite, and files others may rename or delete while open here, as saves are).
#pragma once
#include <fcntl.h>
#include <sys/stat.h>

#include <cstdint>

#ifdef _WIN32
#include <io.h>

namespace hostfile {
int open(const char *path, int flags, int mode = 0);
int64_t pread(int fd, void *to, size_t n, int64_t at);
int64_t pwrite(int fd, const void *from, size_t n, int64_t at);
inline int close(int fd) { return ::_close(fd); }
inline int truncate(int fd, int64_t size) { return ::_chsize_s(fd, size) ? -1 : 0; }
inline uint64_t size(int fd) { return (uint64_t)::_filelengthi64(fd); }
}  // namespace hostfile
#else
#include <unistd.h>

namespace hostfile {
using ::close;
using ::open;
using ::pread;
using ::pwrite;
inline int truncate(int fd, int64_t size) { return ::ftruncate(fd, (off_t)size); }
inline uint64_t size(int fd) {
    struct stat st;
    return ::fstat(fd, &st) ? 0 : (uint64_t)st.st_size;
}
}  // namespace hostfile
#endif
