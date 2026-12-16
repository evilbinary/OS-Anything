# hub/

OSHub：profile 源码包与 component 源码包的本地托管、检索、校验和分发目录。

## 打包 system/profile 源码

```bash
osa package --system raspi5-microkernel-userdrivers-qemu
```

默认生成：

```text
hub/<system-name>-<version>-src.tar.gz
hub/<system-name>-<version>-src.tar.gz.sha256
```

也可以指定目录或归档路径：

```bash
osa package --system raspi5-microkernel-qemu --output hub/raspi5-mk-qemu
osa package --system learning-os-host --output /tmp/learning-os-src.zip
```

profile 源码包内是可直接重建的最小源码树：

```text
<package>/
├─ profiles/<profile>/system.yml   # 唯一清单，不额外生成 package.yml
├─ components/...                  # profile 选中的组件及其相对路径依赖
├─ system/families/...             # 所属 family
├─ system/platforms/...            # profile 指定平台
├─ system/shared/...               # ABI / Binding / driver / lib 元数据
├─ toolchains/...                  # 使用的工具链定义
└─ contracts/...                   # schema
```

二次构建：

```bash
tar -xzf hub/<system-name>-<version>-src.tar.gz -C /tmp
cd /tmp/<system-name>-<version>-src
osa build --system profiles/<profile>/system.yml
osa run --system profiles/<profile>/system.yml
```

也可以从任意目录直接指向包内 `system.yml`，`osa` 会自动定位源码树根：

```bash
osa build --system /tmp/<system-name>-<version>-src/profiles/<profile>/system.yml
```

## 打包 component 源码

```bash
osa package --component hello-service
```

默认生成：

```text
hub/<component-id>-<version>-src.tar.gz
hub/<component-id>-<version>-src.tar.gz.sha256
```

component 包保留 `components/<category>/<id>/` 目录结构，只包含该组件的
`component.yml`、源码、头文件和相关资源；不生成 `package.yml`。分类路径
（例如 `services/vfs`）会使用 `services-vfs-<version>-src.tar.gz` 避免同名冲突。
也可以通过位置参数打包：

```bash
osa package hello-service --output hub/hello-service-src.tar.gz
```

## 批量打包到 hub/

```bash
osa package --all
osa package --all --kind system
osa package --all --kind component
```

批量模式会按默认命名把 profile 和/或 component 源码包及 `.sha256` 写入 `hub/`。

## 可复现归档与校验

- `.tar.gz` / `.tar` / `.zip` 均按固定排序、固定时间戳和权限生成；同一源码重复打包哈希一致。
- 每个归档旁生成 `<archive>.sha256` 侧车文件，包内不增加 `package.yml`。
- `osa hub verify` 校验所有包；`osa install` 安装组件包时默认校验哈希，`--no-verify` 可跳过。

```bash
osa hub verify
osa hub verify --kind component
```

## 查看和搜索 hub 托管内容

```bash
osa hub
osa hub --kind system
osa hub --kind component
osa hub search paging
osa hub search hello --kind component
osa hub info hello-service
osa hub info learning-os-0.1.0-src.tar.gz
osa hub --json
```

`osa hub` 会自动识别：

- `System`：读取包内 `profiles/<profile>/system.yml`；
- `Component`：读取包内 `components/<category>/<id>/component.yml`。

不依赖额外的 `package.yml`。

## 本地安装 / 卸载 hub 中的 component

```bash
osa install hello-service
osa install hello-service@0.1.0
osa install --from hub/hello-service-0.1.0-src.tar.gz
osa install --from /tmp/out/hello-service-src.zip
osa install hello-service --force
osa uninstall hello-service
```

`osa install` 会：

1. 从 `hub/` 查找匹配组件包，或直接读取 `--from` 指定的目录/归档；
2. 对归档校验 `.sha256`（`--no-verify` 可跳过）；
3. 校验包内 `component.yml`；
4. 安装到当前仓库 `components/<category>/<id>/`。

安装后可以直接：

```bash
osa test --component hello-service
osa show hello-service
```
