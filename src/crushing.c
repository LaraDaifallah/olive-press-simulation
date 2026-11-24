// crushing.c - ./crushing <config_file> <in_fd> <out_fd>
#include "stage_runner.h"
#include "stages.h"

int main(int argc, char *argv[])
{
    return run_stage(argc, argv, STAGE_CRUSHING, stage_crushing);
}
