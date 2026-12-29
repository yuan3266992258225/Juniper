#include "oksa.h"

int main(int argc, char **argv) {
    return oksa_command(argc > 1 ? argc - 1 : 0, argc > 1 ? argv + 1 : NULL);
}
