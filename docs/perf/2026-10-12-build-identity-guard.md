# 性能运行时身份清单（2026-10-12）

本轮补上性能冻结工具的源代码—运行时配对检查，避免把旧的 Release 二进制误标成当前源代码的结果。

`scripts/run-perf.py` 在采集时生成 `runtime-identity.json`。清单包含源树内容哈希、每个被测可执行文件的路径／大小／SHA-256、相邻 DLL 的大小／SHA-256、CMakeCache 哈希，以及对整个清单重新计算得到的 `identitySha256`。同一清单可通过 `validate_runtime_identity()` 复算；任一源哈希、运行时字节或清单字段改变都会失败。

冻结现有 Release 运行时时，使用：

```text
python build/freeze-perf-recovery-build.py \
  --record build/<source-record> \
  --archive build/<source-archive>.zip \
  --runtime-manifest build/<measured-run>/runtime-identity.json \
  --output build/<frozen-runtime>
```

冻结脚本会同时检查：

- 清单的身份哈希可以复算；
- 清单源哈希与冻结源记录相同；
- 冻结库存中的每个 EXE／DLL 都在清单中，且大小与 SHA-256 相同；
- 复制后的文件仍与清单相同。

未传 `--runtime-manifest` 的旧调用仍可运行，但 `provenance.json` 会明确写入 `runtimeIdentity.verified=false`，不能称为源—运行时已闭合。

这项清单是运行器观察到的配对证明，`causalBuildVerified` 默认是 `false`。它不能仅凭事后哈希证明增量构建重新编译了每个对象；要排除 stale MOC，测量前必须使用 clean-first 构建或删除对应的 `*_autogen`／`.moc` 产物，再生成运行时清单。清单会阻止“复制了另一套二进制”的错误，但不会把未清理的增量构建伪装成因果证明。

脚本契约由 `python -m unittest scripts/tests/test_run_perf.py` 覆盖；本轮测试为 37/37 通过。
