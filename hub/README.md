# hub/

OSHub：profile 源码包与 component 源码包的本地托管与分发目录。

## 打包 system/profile 源码

```bash
osa package --system raspi5-microkernel-userdrivers-qemu
```

默认生成：

```text
hub/<system-name>-<version>-src.tar.gz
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
```

component 包保留 `components/<category>/<id>/` 目录结构，只包含该组件的
`component.yml`、源码、头文件和相关资源；不生成 `package.yml`。也可以通过
位置参数打包 component：

```bash
osa package hello-service --output hub/hello-service-src.tar.gz
```

## 本地安装 hub 中的 component

```bash
osa install hello-service
osa install hello-service@0.1.0
osa install hello-service --force
```

`osa install` 会从本地 `hub/` 找到匹配的 component 源码包，校验其中的
`component.yml`，然后安装到当前仓库的 `components/<category>/<id>/`。
已存在同名组件时需要显式传 `--force` 覆盖。安装后可以直接：

```bash
osa test --component hello-service
osa show hello-service
```

## 查看 hub 托管内容

```bash
osa hub
osa hub --json
```

`osa hub` 会扫描 `hub/` 下的源码包（目录、`.tar.gz`、`.tgz`、`.tar`、`.zip`），
自动识别：

- `System`：读取包内 `profiles/<profile>/system.yml`，列出系统名、版本、目标、大小和说明；
- `Component`：读取包内 `components/<category>/<id>/component.yml`，列出组件名、版本、目标、大小和说明。

不需要额外的 `package.yml`。
