# Design Document: Mini-UnionFS

## 1. Introduction
Mini-UnionFS is a simplified Union File System implemented in userspace using FUSE (Filesystem in Userspace). It mimics the layering mechanism used by container engines like Docker, where multiple directories (branches) are merged into a single virtual file system. Specifically, it supports a two-layered architecture: a read-only **lower layer** (base image) and a read-write **upper layer** (container layer).

## 2. Architecture and Data Structures

### 2.1 Global State
The file system maintains a global state structure, `struct mini_unionfs_state`, which is initialized at mount time and passed to the FUSE driver.

```c
struct mini_unionfs_state {
    char lower_dir[PATH_MAX];
    char upper_dir[PATH_MAX];
};
```

This structure stores the absolute paths to the underlying physical directories. Absolute paths are resolved during initialization to ensure that the file system remains stable even if the working directory of the process changes.

### 2.2 Path Resolution Strategy
The core challenge of a union file system is resolving a virtual path (e.g., `/config.txt`) to a physical path in either the upper or lower directory while respecting visibility rules.

The `resolve_path()` function implements the following priority:
1. **Whiteout Check**: Before looking for a file, the system checks for a "whiteout" file (`.wh.<filename>`) in the upper directory. If one exists, the virtual path is treated as non-existent (`-ENOENT`), effectively hiding the underlying file in the lower layer.
2. **Upper Layer**: If the file exists physically in the `upper_dir`, that path is returned. This gives the upper layer precedence over the lower layer.
3. **Lower Layer**: If the file is not in the upper layer (and not whiteouted), the system checks the `lower_dir`.
4. **Fallback**: If neither exists, it returns `-ENOENT`.

## 3. Core Mechanisms

### 3.1 Copy-on-Write (CoW)
To support a read-only lower layer while allowing modifications, Mini-UnionFS implements a "Copy-on-Write" strategy.

When a user attempts to `open()` a file with write permissions (`O_WRONLY` or `O_RDWR`):
1. The system checks if the file exists in the `upper_dir`.
2. If it only exists in the `lower_dir`, the `trigger_cow()` function is called.
3. `trigger_cow()` reads the entire content from the lower layer and writes it to a new file in the upper layer with identical permissions.
4. Subsequent writes are performed directly on the new physical file in the upper directory.

### 3.2 Whiteout (Deletion)
Since the lower layer is read-only, physical deletion of its files is impossible. Mini-UnionFS uses "whiteout" files to simulate deletion.

When `unlink()` or `rmdir()` is called:
1. If the file exists in the `upper_dir`, it is physically unlinked.
2. If the file exists in the `lower_dir`, a hidden file prefixed with `.wh.` is created in the corresponding location within the `upper_dir`.
3. The `readdir()` and `getattr()` operations are modified to skip over and ignore any path that has a corresponding whiteout file.

## 4. Edge Case Handling

### 4.1 Re-creating Deleted Files
If a user creates a file (e.g., `touch base.txt`) that was previously deleted (and thus has a `.wh.base.txt` whiteout), the `create()` operation specifically checks for and removes the whiteout file before creating the new physical file in the upper directory. This ensures the "new" file is visible and not hidden by the old whiteout.

### 4.2 Directory Merging
The `readdir()` operation merges entries from both layers. To avoid duplicate entries when a file exists in both, the implementation maintains a logical set of seen names. It prioritizes upper layer entries and strictly ignores any entry that has a corresponding whiteout file in the upper directory.

### 4.3 Nested Directories
Whiteouts and path resolution are performed recursively. For a file at `/dir/subdir/file.txt`, the whiteout would be located at `{upper_dir}/dir/subdir/.wh.file.txt`. The system assumes that directory structures in the upper layer are created as needed to house whiteouts or CoW files.

## 5. Performance Considerations
The current implementation uses standard POSIX `lstat` and `access` calls for path resolution. While efficient for small trees, large directory structures might benefit from caching dentry lookups. However, for the scope of Mini-UnionFS, direct physical resolution ensures consistency without complex cache invalidation logic.
