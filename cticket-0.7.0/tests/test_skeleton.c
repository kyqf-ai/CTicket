/* 冒烟测试：公开符号可链接，约定性函数行为正确。 */
#include <stdio.h>
#include <string.h>
#include "cticket.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

int main(void) {
    TkPrinterProfile p;
    CHECK(strcmp(tk_version(), CTICKET_VERSION) == 0);
    CHECK(tk_version_number() == CTICKET_VERSION_NUMBER);
    CHECK(strcmp(tk_strerror(TK_OK), "ok") == 0);
    CHECK(tk_mm_to_px(2540, 180) == 180);
    CHECK(TK_STRIDE_1BPP(33) == 8);
    tk_profile_default(&p); CHECK(p.mode == TK_MODE_TEXT);
    /* 约定 C1：失败时 out 参数置 NULL */
    /* 纯 C 核心已全部实现；Win32 层（tkw_*）只能在 Windows 上验证 */
    printf(fails ? "%d failure(s)\n" : "all skeleton checks passed\n", fails);
    return fails != 0;
}
