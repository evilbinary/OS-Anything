# harness/

`osa`：把 seed / system 的构建、运行、验证、教学封装成 Agent 可调用的接口。

```
harness/
├─ osa/
│  ├─ cli.py             # Click 入口（--json）
│  ├─ repl.py            # prompt_toolkit 皮肤
│  ├─ backend/
│  │  ├─ builder.py      # 调 toolchain.build
│  │  ├─ runner.py       # sim / qemu / metal
│  │  ├─ verifier.py     # 读 verify suites，产出 verify.json
│  │  └─ debugger.py     # GDB / trace 回放
│  └─ teach/
│     ├─ events.py       # build/run/verify/hint/diff/explain 事件
│     ├─ hints.py        # 三级提示
│     └─ mastery.py      # 概念掌握度
└─ tests/
```

原则：

- CLI/JSON 是 API；REPL 是皮肤；MCP 是另一个皮肤。
- 所有命令返回统一信封，带 `run_id`。
- 代码历史用 git；`.osa/` 只放 harness 状态。
- 失败要响：缺工具链、不兼容、验证失败都返回稳定错误码。

```bash
pip install -e harness/
osa doctor
osa list --json
```

实现状态：目录与契约已就位，代码从 `cli.py` / `builder.py` / `verifier.py` 开始。
