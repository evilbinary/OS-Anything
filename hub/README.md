# hub/

OSHub：seed / profile / 组件的注册与分发中心。**v0.5 才做，现在只有说明。**

它解决：

- 发现：`osa search paging`
- 安装：`osa init paging@0.3.1`
- 兼容：`provides/requires`、`targets`、`language`
- 信任：签名、哈希、CI 结果、verified 徽章
- 教学：概念、先修、难度、预计时间
- 复用：一个 seed 被多个 profile 使用

它不做什么：

- 不参与运行时；
- 不托管任意二进制；
- 不替代 `components/` 本地目录；
- 不要求联网才能用（本地优先，Hub 是可选）。

v0.1 只需要 `contracts/hub.schema.yml` 和本地 `components/`；等组件多了再接远端。
