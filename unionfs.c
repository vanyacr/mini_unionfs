#include "unionfs.h"
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <dirent.h>
#include <sys/stat.h>
#include <stdlib.h>
#include <libgen.h>

/**
 * Returns 1 if a whiteout file exists for the given path, 0 otherwise.
 */
int is_whiteout(const char *path) {
    char wh_path[PATH_MAX];
    char path_copy[PATH_MAX];
    strncpy(path_copy, path, PATH_MAX);
    
    char *dname = dirname(path_copy);
    strncpy(path_copy, path, PATH_MAX);
    char *bname = basename(path_copy);

    if (strcmp(dname, "/") == 0) {
        snprintf(wh_path, sizeof(wh_path), "%s/.wh.%s", UNIONFS_DATA->upper_dir, bname);
    } else {
        snprintf(wh_path, sizeof(wh_path), "%s%s/.wh.%s", UNIONFS_DATA->upper_dir, dname, bname);
    }
    
    return access(wh_path, F_OK) == 0;
}

/**
 * Creates a whiteout file in the upper directory for the given path.
 */
int create_whiteout(const char *path) {
    char wh_path[PATH_MAX];
    char path_copy[PATH_MAX];
    strncpy(path_copy, path, PATH_MAX);
    
    char *dname = dirname(path_copy);
    strncpy(path_copy, path, PATH_MAX);
    char *bname = basename(path_copy);

    if (strcmp(dname, "/") == 0) {
        snprintf(wh_path, sizeof(wh_path), "%s/.wh.%s", UNIONFS_DATA->upper_dir, bname);
    } else {
        snprintf(wh_path, sizeof(wh_path), "%s%s/.wh.%s", UNIONFS_DATA->upper_dir, dname, bname);
    }

    int fd = open(wh_path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd == -1) return -errno;
    close(fd);
    return 0;
}

int resolve_path(const char *path, char *resolved_path) {
    if (is_whiteout(path)) {
        return -ENOENT;
    }

    // Check upper
    snprintf(resolved_path, PATH_MAX, "%s%s", UNIONFS_DATA->upper_dir, path);
    if (access(resolved_path, F_OK) == 0) {
        return 0;
    }

    // Check lower
    snprintf(resolved_path, PATH_MAX, "%s%s", UNIONFS_DATA->lower_dir, path);
    if (access(resolved_path, F_OK) == 0) {
        return 0;
    }

    return -ENOENT;
}

/**
 * Triggers Copy-on-Write: copies a file from lower_dir to upper_dir.
 */
int trigger_cow(const char *path) {
    char lower_path[PATH_MAX];
    char upper_path[PATH_MAX];

    snprintf(lower_path, PATH_MAX, "%s%s", UNIONFS_DATA->lower_dir, path);
    snprintf(upper_path, PATH_MAX, "%s%s", UNIONFS_DATA->upper_dir, path);

    // If already in upper, no need to COW
    if (access(upper_path, F_OK) == 0) return 0;

    // Check if it exists in lower
    struct stat st;
    if (lstat(lower_path, &st) == -1) return -errno;

    // Open source and dest
    int fd_in = open(lower_path, O_RDONLY);
    if (fd_in == -1) return -errno;

    int fd_out = open(upper_path, O_WRONLY | O_CREAT | O_TRUNC, st.st_mode);
    if (fd_out == -1) {
        int err = errno;
        close(fd_in);
        return -err;
    }

    char buf[8192];
    ssize_t nread;
    while ((nread = read(fd_in, buf, sizeof(buf))) > 0) {
        if (write(fd_out, buf, nread) != nread) {
            int err = errno;
            close(fd_in);
            close(fd_out);
            return -err;
        }
    }

    close(fd_in);
    close(fd_out);
    return 0;
}

// Basic POSIX Operations
static int unionfs_getattr(const char *path, struct stat *stbuf, struct fuse_file_info *fi) {
    (void) fi;
    char res_path[PATH_MAX];
    int res = resolve_path(path, res_path);
    if (res != 0) return res;

    if (lstat(res_path, stbuf) == -1) return -errno;
    return 0;
}

static int unionfs_readdir(const char *path, void *buf, fuse_fill_dir_t filler, off_t offset, struct fuse_file_info *fi, enum fuse_readdir_flags flags) {
    (void) offset; (void) fi; (void) flags;
    char upper_path[PATH_MAX];
    char lower_path[PATH_MAX];

    snprintf(upper_path, PATH_MAX, "%s%s", UNIONFS_DATA->upper_dir, path);
    snprintf(lower_path, PATH_MAX, "%s%s", UNIONFS_DATA->lower_dir, path);

    filler(buf, ".", NULL, 0, 0);
    filler(buf, "..", NULL, 0, 0);

    // Track names to avoid duplicates and handle whiteouts
    // In a real implementation, we'd use a hash set. 
    // Here we'll just iterate both.
    
    DIR *dp;
    struct dirent *de;

    // Read upper
    dp = opendir(upper_path);
    if (dp) {
        while ((de = readdir(dp)) != NULL) {
            if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0) continue;
            if (strncmp(de->d_name, ".wh.", 4) == 0) continue; // Skip whiteouts
            filler(buf, de->d_name, NULL, 0, 0);
        }
        closedir(dp);
    }

    // Read lower
    dp = opendir(lower_path);
    if (dp) {
        while ((de = readdir(dp)) != NULL) {
            if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0) continue;
            
            // Skip if exists in upper or if whiteouted
            char upper_item[PATH_MAX];
            snprintf(upper_item, PATH_MAX, "%s/%s", upper_path, de->d_name);
            char wh_item[PATH_MAX];
            snprintf(wh_item, PATH_MAX, "%s/.wh.%s", upper_path, de->d_name);
            
            if (access(upper_item, F_OK) == 0 || access(wh_item, F_OK) == 0) continue;
            
            filler(buf, de->d_name, NULL, 0, 0);
        }
        closedir(dp);
    }

    return 0;
}

static int unionfs_open(const char *path, struct fuse_file_info *fi) {
    char res_path[PATH_MAX];
    
    // If opening for writing, trigger COW
    if ((fi->flags & O_ACCMODE) != O_RDONLY) {
        int res = trigger_cow(path);
        if (res != 0 && res != -ENOENT) return res;
    }

    int res = resolve_path(path, res_path);
    if (res != 0) return res;

    int fd = open(res_path, fi->flags);
    if (fd == -1) return -errno;

    fi->fh = fd;
    return 0;
}

static int unionfs_read(const char *path, char *buf, size_t size, off_t offset, struct fuse_file_info *fi) {
    (void) path;
    int res = pread(fi->fh, buf, size, offset);
    if (res == -1) return -errno;
    return res;
}

static int unionfs_write(const char *path, const char *buf, size_t size, off_t offset, struct fuse_file_info *fi) {
    (void) path;
    int res = pwrite(fi->fh, buf, size, offset);
    if (res == -1) return -errno;
    return res;
}

static int unionfs_release(const char *path, struct fuse_file_info *fi) {
    (void) path;
    close(fi->fh);
    return 0;
}

static int unionfs_create(const char *path, mode_t mode, struct fuse_file_info *fi) {
    char upper_path[PATH_MAX];
    snprintf(upper_path, PATH_MAX, "%s%s", UNIONFS_DATA->upper_dir, path);

    // If there was a whiteout, remove it
    char wh_path[PATH_MAX];
    char path_copy[PATH_MAX];
    strncpy(path_copy, path, PATH_MAX);
    char *dname = dirname(path_copy);
    strncpy(path_copy, path, PATH_MAX);
    char *bname = basename(path_copy);
    snprintf(wh_path, sizeof(wh_path), "%s%s/.wh.%s", UNIONFS_DATA->upper_dir, strcmp(dname, "/") == 0 ? "" : dname, bname);
    unlink(wh_path);

    int fd = open(upper_path, fi->flags, mode);
    if (fd == -1) return -errno;

    fi->fh = fd;
    return 0;
}

static int unionfs_unlink(const char *path) {
    char upper_path[PATH_MAX];
    snprintf(upper_path, PATH_MAX, "%s%s", UNIONFS_DATA->upper_dir, path);

    if (access(upper_path, F_OK) == 0) {
        if (unlink(upper_path) == -1) return -errno;
    }

    // Check if it exists in lower to create whiteout
    char lower_path[PATH_MAX];
    snprintf(lower_path, PATH_MAX, "%s%s", UNIONFS_DATA->lower_dir, path);
    if (access(lower_path, F_OK) == 0) {
        return create_whiteout(path);
    }

    return 0;
}

static int unionfs_mkdir(const char *path, mode_t mode) {
    char upper_path[PATH_MAX];
    snprintf(upper_path, PATH_MAX, "%s%s", UNIONFS_DATA->upper_dir, path);
    
    if (mkdir(upper_path, mode) == -1) return -errno;
    return 0;
}

static int unionfs_rmdir(const char *path) {
    char upper_path[PATH_MAX];
    snprintf(upper_path, PATH_MAX, "%s%s", UNIONFS_DATA->upper_dir, path);

    if (access(upper_path, F_OK) == 0) {
        if (rmdir(upper_path) == -1) return -errno;
    }

    char lower_path[PATH_MAX];
    snprintf(lower_path, PATH_MAX, "%s%s", UNIONFS_DATA->lower_dir, path);
    if (access(lower_path, F_OK) == 0) {
        return create_whiteout(path);
    }

    return 0;
}

struct fuse_operations unionfs_oper = {
    .getattr = unionfs_getattr,
    .readdir = unionfs_readdir,
    .open    = unionfs_open,
    .read    = unionfs_read,
    .write   = unionfs_write,
    .release = unionfs_release,
    .create  = unionfs_create,
    .unlink  = unionfs_unlink,
    .mkdir   = unionfs_mkdir,
    .rmdir   = unionfs_rmdir,
};
