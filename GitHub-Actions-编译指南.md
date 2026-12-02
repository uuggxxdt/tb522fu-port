# 编译指南（最简单路径）

只需 4 步，全程网页。

---

## 准备：解压上传包

把 `TB522FU-上传包.zip` 解压到桌面，得到一个文件夹，里面是一堆文件 + 一个 `.github` 目录。

> Windows 默认不显示 `.github`（点名的隐藏文件夹）。在资源管理器里勾上 **查看 → 显示 → 隐藏的项目**，确认能看到它。

---

## 第 1 步：建仓库

1. 打开 https://github.com 并登录
2. 右上角 **+** → **New repository**
3. Repository name 填 `tb522fu-port`
4. 选 **Public**
5. 不要勾任何初始化选项
6. 点 **Create repository**

---

## 第 2 步：上传文件

1. 在新仓库页面点 **uploading an existing file** 链接
2. 打开解压后的文件夹，**Ctrl+A 全选**（包括 `.github`）
3. 把它们**拖进浏览器**的上传区域
4. 等文件列表出现（约 60 个），点下方 **Commit changes**

> 如果拖拽后看不到 `.github`，用第 4 步的备用方案。

---

## 第 3 步：跑编译

1. 点仓库顶部 **Actions**
2. 左侧点 **build-tb522fu-kernel**
3. 右侧 **Run workflow** → 分支 `main` → 绿色 **Run workflow**
4. 等 30-60 分钟（刷新页面看进度）

---

## 第 4 步：拿结果

**成功（绿勾）**：页面下方 **Artifacts** → 下载 `tb522fu-kernel.zip`

里面：
- `Image` / `Image.gz` — 内核镜像
- `modules.tar.gz` — 三个驱动的 .ko
- `dtbs.tar.gz` — DTB
- `build.log` — 完整日志

**失败（红叉）**：点进失败的步骤 → 找到 `error:` 开头的行 → 复制给我。

---

## 备用方案：`.github` 没上传成功

1. 仓库页 → **Add file** → **Create new file**
2. 文件名输入：`.github/workflows/build-kernel.yml`
3. 把本地 `.github/workflows/build-kernel.yml` 用记事本打开，**Ctrl+A / Ctrl+C**
4. 粘贴到网页编辑框
5. 点 **Commit changes**

---

## 我要什么

只要两样之一：

- 绿的 → 告诉我，我们进下一步（刷机验证）
- 红的 → 把 `build.log` 或失败步骤里 `error:` 那几行贴给我

---

## 常见问题

| 问题 | 处理 |
|---|---|
| 找不到 Actions 标签 | 仓库是空的或私有仓库 Actions 被禁用；确认已提交文件 |
| Run workflow 按钮是灰的 | 文件没提交到 `main` 分支 |
| 报错 `基线缺少 panel-novatek-nt36536.c` | Run 时 baseline 填 `master` |
| 报错 `permission denied: ./port/build.sh` | 工作流里已经 `chmod +x`，若仍报就把该行贴我 |
| 跑太久超时 | 正常第一次要拉内核源码，改 `timeout-minutes: 180` |
