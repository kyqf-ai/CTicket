/* 测试辅助：把 C 字节数组夹具写成二进制 .frf，供 test_cli.sh 使用。 */
#include <stdio.h>
#include <string.h>
#include "frf_sample.h"
#include "frf_report_sample.h"

int main(int argc, char **argv) {
    FILE *f;
    const unsigned char *p;
    size_t n;
    if (argc != 3) { fprintf(stderr, "usage: frf_dump weigh|report out.frf\n"); return 2; }
    if (strcmp(argv[1], "weigh") == 0) { p = frf_sample; n = sizeof frf_sample; }
    else if (strcmp(argv[1], "report") == 0) { p = frf_report_sample; n = sizeof frf_report_sample; }
    else { fprintf(stderr, "unknown fixture\n"); return 2; }
    f = fopen(argv[2], "wb");
    if (!f) { perror(argv[2]); return 1; }
    if (fwrite(p, 1, n, f) != n) { fclose(f); return 1; }
    return fclose(f) == 0 ? 0 : 1;
}
