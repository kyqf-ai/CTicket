# 参与贡献

- 改代码只改 `src/` 和 `include/`。`dist/` 由 `python3 tools/amalgamate.py` 生成，请一并提交。
- 提交前运行 `sh build.sh`（全部测试与接口检查）。
- 修缺陷请附带能在修复前失败的回归用例。
- 语言标准 C99，零第三方依赖。
- Windows 打印相关的反馈，请写明系统版本、打印机型号、驱动和纸张尺寸。
