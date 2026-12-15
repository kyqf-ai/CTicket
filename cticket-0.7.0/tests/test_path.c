/* UTF-8 文件路径（0.5.2）：转换函数的边界 + 往中文目录/中文文件名保存与读取。
** Windows 上 tkI_fopen 等走 UTF-16 宽字符；转换函数本身与平台无关，所以在 Linux 上也能测到。 */
#include <stdio.h>
#include <string.h>
#ifdef _WIN32
#  include <direct.h>
#  include <wchar.h>
#else
#  include <sys/stat.h>
#  include <unistd.h>
#endif
#include "cticket.h"
#include "tk_internal.h"
#include "tk_test.h"

/* 建/删目录：Windows 上必须走宽字符，_mkdir 会把 UTF-8 当 ANSI 建出乱码目录（这正是 0.5.1 宿主遇到的问题） */
static void mkdir_u8(const char *d) {
#ifdef _WIN32
    uint16_t w[260]; if (tkI_utf8_to_utf16(d, w, 260) > 0) _wmkdir((const wchar_t *)w);
#else
    mkdir(d, 0777);
#endif
}
static void rmdir_u8(const char *d) {
#ifdef _WIN32
    uint16_t w[260]; if (tkI_utf8_to_utf16(d, w, 260) > 0) _wrmdir((const wchar_t *)w);
#else
    rmdir(d);
#endif
}

static void test_utf16(void) {
    uint16_t u[16];
    CHECK_EQ(tkI_utf8_to_utf16("", u, 16), 0);
    CHECK_EQ(tkI_utf8_to_utf16("abc", u, 16), 3);
    CHECK(u[0] == 'a' && u[2] == 'c' && u[3] == 0);
    /* 磅单模板 = E7A3 85 / E58D95 / E6A8A1 / E69DBF */
    CHECK_EQ(tkI_utf8_to_utf16("\xE7\xA3\x85\xE5\x8D\x95\xE6\xA8\xA1\xE6\x9D\xBF", u, 16), 4);
    CHECK(u[0] == 0x78C5 && u[1] == 0x5355 && u[2] == 0x6A21 && u[3] == 0x677F);
    CHECK_EQ(tkI_utf8_to_utf16("\xF0\x9F\x98\x80", u, 16), 2);                 /* U+1F600 -> D83D DE00 */
    CHECK(u[0] == 0xD83D && u[1] == 0xDE00);
    CHECK_EQ(tkI_utf8_to_utf16("\xF0\x9F\x98\x80", NULL, 0), 2);               /* 只计数 */
    CHECK_EQ(tkI_utf8_to_utf16("abcd", u, 4), -1);                              /* 放不下结尾 0 */
    CHECK_EQ(tkI_utf8_to_utf16("abcd", u, 5), 4);
    CHECK_EQ(tkI_utf8_to_utf16("\xC0\x80", u, 16), -1);                         /* 过长编码 */
    CHECK_EQ(tkI_utf8_to_utf16("\xE0\x80\x80", u, 16), -1);
    CHECK_EQ(tkI_utf8_to_utf16("\xED\xA0\x80", u, 16), -1);                     /* 代理区 */
    CHECK_EQ(tkI_utf8_to_utf16("\xF4\x90\x80\x80", u, 16), -1);                 /* > U+10FFFF */
    CHECK_EQ(tkI_utf8_to_utf16("\xE7\xA3", u, 16), -1);                         /* 截断 */
    CHECK_EQ(tkI_utf8_to_utf16("\xE7\xA3" "a", u, 16), -1);                     /* 续字节错误 */
    CHECK_EQ(tkI_utf8_to_utf16("\xB0\xF5", u, 16), -1);                         /* GBK 字节（老宿主的 ANSI 路径） */
    CHECK_EQ(tkI_utf8_to_utf16(NULL, u, 16), -1);
}

static TkTemplate *mk(void) {
    TkTemplate *t = NULL; TkTemplateMeta m; memset(&m, 0, sizeof m);
    m.name = "t"; m.paperW = 24130; m.paperH = 13970; m.copies = 1; m.grid.cpi = TK_CPI_12; m.grid.lpi = TK_LPI_8;
    m.defaultFont = "SimSun"; m.defaultFontHeight = 370;
    CHECK_EQ(tk_template_new(&m, &t), TK_OK);
    return t;
}

static void test_chinese_dir(void) {
    const char *dir = "path_test_\xE7\xA3\x85\xE5\x8D\x95\xE6\xA8\xA1\xE6\x9D\xBF";        /* path_test_磅单模板 */
    char f[200], g[200]; TkTemplate *t = mk(), *r = NULL; TkPrinterProfile p, q;
    mkdir_u8(dir);
    snprintf(f, sizeof f, "%s/\xE5\x87\xBA\xE5\x8E\x82\xE7\xA3\x85\xE5\x8D\x95.ctkt", dir);   /* 出厂磅单.ctkt */
    CHECK_EQ(tk_template_save(t, f), TK_OK);
    CHECK_EQ(tk_template_save(t, f), TK_OK);                                      /* 覆盖保存（rename 已存在目标） */
    CHECK_EQ(tk_template_load(f, 0, &r), TK_OK);
    CHECK(r != NULL);
    { char tmp[220]; snprintf(tmp, sizeof tmp, "%s.tmp", f); FILE *x = tkI_fopen(tmp, "rb"); CHECK(x == NULL); if (x) fclose(x); }   /* 不留 .tmp */
    tk_template_free(r); tk_template_free(t);

    snprintf(g, sizeof g, "%s/\xE6\x89\x93\xE5\x8D\xB0\xE6\x9C\xBA.ini", dir);               /* 打印机.ini */
    tk_profile_default(&p); p.offsetX = 123; p.offsetY = -45;
    CHECK_EQ(tk_profile_save(&p, g), TK_OK);
    CHECK_EQ(tk_profile_load(g, &q), TK_OK);
    CHECK(q.offsetX == 123 && q.offsetY == -45);

    CHECK_EQ(tkI_remove(f), 0); CHECK_EQ(tkI_remove(g), 0);
    CHECK(tkI_remove(f) != 0);
    rmdir_u8(dir);
    CHECK_EQ(tk_template_load(f, 0, &r), TK_E_IO);                                /* 不存在 -> IO 错误，不崩 */
}

int main(void) {
    RUN(test_utf16); RUN(test_chinese_dir);
    return TEST_REPORT();
}
