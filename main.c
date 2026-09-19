#include "unionfs.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>

static void usage(const char *progname) {
    fprintf(stderr, "Usage: %s <lower_dir> <upper_dir> <mount_point> [fuse_options]\n", progname);
}

int main(int argc, char *argv[]) {
    if (argc < 4) {
        usage(argv[0]);
        return 1;
    }

    struct mini_unionfs_state *state = malloc(sizeof(struct mini_unionfs_state));
    if (!state) {
        perror("malloc");
        return 1;
    }

    // Capture lower and upper dirs
    // We use realpath to get absolute paths to avoid issues with chdir
    if (!realpath(argv[1], state->lower_dir)) {
        perror("realpath lower_dir");
        free(state);
        return 1;
    }
    if (!realpath(argv[2], state->upper_dir)) {
        perror("realpath upper_dir");
        free(state);
        return 1;
    }

    // Shift arguments to keep only progname and mount_point + extra options
    // So argv[0] stays, argv[1] becomes argv[3], etc.
    // Actually, it's easier to just create a new argv for fuse_main.
    char **fuse_argv = malloc(sizeof(char *) * argc);
    fuse_argv[0] = argv[0];
    fuse_argv[1] = argv[3]; // The mount point
    for (int i = 4; i < argc; i++) {
        fuse_argv[i - 2] = argv[i];
    }
    int fuse_argc = argc - 2;

    printf("Mini-UnionFS Mounting...\n");
    printf("Lower Layer: %s\n", state->lower_dir);
    printf("Upper Layer: %s\n", state->upper_dir);
    printf("Mount Point: %s\n", argv[3]);

    int res = fuse_main(fuse_argc, fuse_argv, &unionfs_oper, state);

    free(fuse_argv);
    free(state);
    return res;
}
