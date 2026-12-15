#include <stdio.h>
#include "cticket.h"
#include "tk_test.h"

static void write_file(const char *path, const char *s) { FILE *f = fopen(path, "wb"); fputs(s, f); fclose(f); }

static void test_profile(void) {
    TkPrinterProfile p, q;
    tk_profile_default(&p);
    CHECK_EQ(p.mode, TK_MODE_TEXT); CHECK_EQ(p.offsetX, 0); CHECK_EQ(p.deviceFont[0], 0);
    p.offsetX = -35; p.offsetY = 120; p.feedAdjust = 7; p.mode = TK_MODE_RASTER; strcpy(p.deviceFont, "Draft 10cpi"); p.forceDpiX = 180; p.forceDpiY = 360;
    CHECK_EQ(tk_profile_save(&p, "prof_test.ini"), TK_OK);
    CHECK_EQ(tk_profile_save(&p, "prof_test.ini"), TK_OK);                /* 覆盖 */
    CHECK_EQ(tk_profile_load("prof_test.ini", &q), TK_OK);
    CHECK(memcmp(&p, &q, sizeof p) == 0 || (p.offsetX == q.offsetX && p.offsetY == q.offsetY && p.feedAdjust == q.feedAdjust &&
          p.mode == q.mode && p.forceDpiX == q.forceDpiX && p.forceDpiY == q.forceDpiY && strcmp(p.deviceFont, q.deviceFont) == 0));
    CHECK_STR(q.deviceFont, "Draft 10cpi");

    /* 宽松解析：BOM、CRLF、注释、空白、其它节、未知键、缺失键 */
    write_file("prof_test.ini", "\xEF\xBB\xBF; comment\r\n[other]\r\noffsetX=999999\r\n[cticket]\r\n  offsetY = 25 \r\n# x\r\nunknown=1\r\nmode=raster\r\n");
    CHECK_EQ(tk_profile_load("prof_test.ini", &q), TK_OK);
    CHECK_EQ(q.offsetX, 0); CHECK_EQ(q.offsetY, 25); CHECK_EQ(q.mode, TK_MODE_RASTER); CHECK_EQ(q.forceDpiX, 0);

    /* 非法内容：返回 FORMAT，且 out 为默认值 */
    q.offsetX = 77;
    write_file("prof_test.ini", "[cticket]\noffsetX=abc\n");        CHECK_EQ(tk_profile_load("prof_test.ini", &q), TK_E_FORMAT); CHECK_EQ(q.offsetX, 0);
    write_file("prof_test.ini", "[cticket]\noffsetX=99999\n");      CHECK_EQ(tk_profile_load("prof_test.ini", &q), TK_E_FORMAT);
    write_file("prof_test.ini", "[cticket]\nmode=fast\n");          CHECK_EQ(tk_profile_load("prof_test.ini", &q), TK_E_FORMAT);
    write_file("prof_test.ini", "[cticket]\ndpiX=50\n");            CHECK_EQ(tk_profile_load("prof_test.ini", &q), TK_E_FORMAT);
    write_file("prof_test.ini", "[cticket]\nnoequals\n");           CHECK_EQ(tk_profile_load("prof_test.ini", &q), TK_E_FORMAT);
    write_file("prof_test.ini", "[cticket]\ndeviceFont=0123456789012345678901234567890123456789012345678901234567890123\n");
    CHECK_EQ(tk_profile_load("prof_test.ini", &q), TK_E_FORMAT);                                       /* 64 字节放不下 */
    write_file("prof_test.ini", "");                                CHECK_EQ(tk_profile_load("prof_test.ini", &q), TK_OK);   /* 空文件=默认 */
    remove("prof_test.ini");
    CHECK_EQ(tk_profile_load("prof_test.ini", &q), TK_E_IO);
    CHECK_EQ(tk_profile_load(NULL, &q), TK_E_INVALID_ARG);
    strcpy(p.deviceFont, "a\nb"); CHECK_EQ(tk_profile_save(&p, "prof_test.ini"), TK_E_INVALID_ARG);
}
int main(void) { RUN(test_profile); return TEST_REPORT(); }
