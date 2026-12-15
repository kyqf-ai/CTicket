/* 极简测试框架：CHECK 失败只计数不中断；main 末尾用 TEST_REPORT 汇总。 */
#ifndef TK_TEST_H
#define TK_TEST_H
#include <stdio.h>
#include <string.h>
static int tk_t_fails, tk_t_checks;
#define CHECK(c) do { tk_t_checks++; if (!(c)) { printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); tk_t_fails++; } } while (0)
#define CHECK_EQ(a, b) CHECK((a) == (b))
#define CHECK_STR(a, b) do { const char *a_ = (a), *b_ = (b); tk_t_checks++; \
    if (!a_ || !b_ || strcmp(a_, b_) != 0) { printf("FAIL %s:%d  \"%s\" != \"%s\"\n", __FILE__, __LINE__, a_ ? a_ : "(null)", b_ ? b_ : "(null)"); tk_t_fails++; } } while (0)
#define RUN(fn) do { printf("  %s\n", #fn); fn(); } while (0)
#define TEST_REPORT() (printf("%d checks, %d failure(s)\n", tk_t_checks, tk_t_fails), tk_t_fails != 0)
#endif
