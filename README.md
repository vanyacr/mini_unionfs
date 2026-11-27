# Mini-UnionFS

A FUSE-based union filesystem that simulates layered filesystem behavior using multiple directory layers.

## Features

- Layered filesystem implementation
- Copy-on-write semantics
- Whiteout-based deletion
- FUSE-based filesystem
- Automated testing

## Technologies

- C
- FUSE
- Linux/Unix
- Make

## Project Structure

| File | Description |
|------|-------------|
| `main.c` | Program entry point and FUSE setup |
| `unionfs.c` | Union filesystem implementation |
| `unionfs.h` | Header definitions |
| `Makefile` | Build configuration |
| `test_unionfs.sh` | Automated test suite |
| `Design_Document.md` | Project design documentation |

## Build

```bash
make
