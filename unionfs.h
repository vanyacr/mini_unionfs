#ifndef UNIONFS_H
#define UNIONFS_H

#define FUSE_USE_VERSION 31
#include <fuse.h>
#include <limits.h>

// Global state passed to fuse_main
struct mini_unionfs_state {
    char lower_dir[PATH_MAX];
    char upper_dir[PATH_MAX];
};

#define UNIONFS_DATA ((struct mini_unionfs_state *) fuse_get_context()->private_data)

/**
 * Helper function to resolve paths:
 * 1. Check if upper_dir + "/.wh.<filename>" exists -> return -ENOENT (whiteout).
 * 2. Check if upper_dir + "/<path>" exists -> return this path.
 * 3. Check if lower_dir + "/<path>" exists -> return this path.
 * 4. Otherwise, return -ENOENT.
 * 
 * resolved_path must be a buffer of at least PATH_MAX size.
 * Returns 0 on success, -errno on failure.
 */
int resolve_path(const char *path, char *resolved_path);

/**
 * Returns 1 if a whiteout file exists for the given path, 0 otherwise.
 */
int is_whiteout(const char *path);

/**
 * Creates a whiteout file in the upper directory for the given path.
 */
int create_whiteout(const char *path);

/**
 * Triggers Copy-on-Write: copies a file from lower_dir to upper_dir.
 */
int trigger_cow(const char *path);

// FUSE operations
extern struct fuse_operations unionfs_oper;

#endif // UNIONFS_H
