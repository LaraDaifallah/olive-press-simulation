// malaxation.c - ./malaxation <config_file> <in_fd> <out_fd>
#include "stage_runner.h"
#include "stages.h"

int main(int argc, char *argv[])
{
    return run_stage(argc, argv, STAGE_MALAXATION, stage_malaxation);
}
