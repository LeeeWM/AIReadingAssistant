# 离线词典格式与许可

程序不随仓库分发任何真实词典数据（避免未授权内容）。缺少词典时，查询仍可正常使用，只是浮窗省略 IPA、词性与基础释义，生词本中的对应字段为空。

## 放置位置与加载

- 默认读取 `%APPDATA%\ReadingAssistant\dictionary.json`；也可用环境变量 `READING_ASSISTANT_DICTIONARY` 指向其他文件。
- 文件缺失或 JSON 无效时不报错阻断查询，按“无词典降级”处理。
- 词典只负责 IPA、基础词性、词形还原、基础释义和常见搭配；语境消歧和中文解释仍由本地模型完成。

## JSON 结构

```json
{
  "meta": {
    "name": "词典名称",
    "version": "版本号",
    "license": "许可证（例如 CC BY-SA 4.0）",
    "source": "来源与获取地址"
  },
  "entries": {
    "try": {
      "pos": "v.",
      "zh": "尝试",
      "definition": "make an attempt",
      "ipa": ["traɪ"],
      "forms": ["tried", "tries", "trying"],
      "collocations": ["try to do"]
    },
    "read": [
      { "pos": "v.", "zh": "阅读", "ipa": ["riːd"] },
      { "pos": "v.", "zh": "朗读（过去式）", "ipa": ["red"] }
    ]
  }
}
```

- `meta` 四个字段记录来源、许可和版本；导入真实词典时请如实填写并保留原许可文件。
- `entries` 的键是原形，命中时会保留用户实际选中的词形（`matchedForm`），并返回原形（`lemma`）。
- 一个词头可以有多个读音或多个词性/义项：值可以是单个对象，也可以是对象数组。程序会返回全部匹配结果，避免只显示一个可能错误的读音。
- `forms` 用于词形变化匹配；`collocations` 仅作为词典信息保留。
- `tests/fixtures/dictionary-sample.json` 是构造的测试样本（CC0-1.0，不是真实词典），用于验证加载、多义项与无词典降级。

# 欧路词典（MDict .mdx）导入与索引

浮窗「词典区」（AI 解释下方第二位）的内容来自用户本机已装的欧路词典词库，仓库里**不含**任何真实词库内容。

## 固定来源（只有这两本）

| 来源 key | 显示书名 | 识别方式（`Dicts\<hash>\*.mdx` 文件名） |
| --- | --- | --- |
| `etymology` | 优词英语词源词典 | 文件名含「优词英语词源词典」 |
| `comprehensive` | 英汉大词典（第2版） | 文件名含「英汉大词典」 |

只用文件名匹配，不用 40 位 hash 目录名（重装词库会换目录名）。只找到一本时只显示那一本，两本都没找到则不显示词典区。

## 导入工具

```powershell
python tools/import_eudic_dicts.py                     # 默认从 %APPDATA%\Francochinois\eudic\Dicts 导入
python tools/import_eudic_dicts.py --verify            # 导入后打印样本词查询结果
python tools/import_eudic_dicts.py --dict-dir D:\Eudic\Dicts --out D:\tmp\eudic-dicts.db
python tools/import_eudic_dicts.py --mdx etymology=D:\x\优词英语词源词典.mdx
```

- 纯 Python 标准库（`zlib` + `sqlite3`），不需要 `readmdict`/`mdict` 等第三方包。
- 输出：`%APPDATA%\ReadingAssistant\eudic-dicts.db`（可用环境变量 `READING_ASSISTANT_EUDIC_DB` 指向别处）。
- 索引可随时删除重建；重建前先删除表，`VACUUM` 后是单个文件。
- 本机实测（2026-12）：`优词英语词源词典` 26557 条、`英汉大词典（第2版）` 223792 条，索引 69 MB，导入约 15 秒。

## MDX 2.0 读取要点（工具里的实现）

两本词库都是 `GeneratedByEngineVersion="2.0"`、`Format="Html"`、`Encoding="UTF-8"`、`StripKey="Yes"`、`Encrypted="2"`：

```
uint32    header size（含 4 字节自身）
utf-16le  <Dictionary .../> 头文本，尾部补零到 4 字节边界
uint32    header 的 adler32（小端）
uint64×5  num_key_blocks, num_entries, key_block_info 解压/压缩大小, 词块总字节数
bytes     key_block_info（跳读：key block 自带条目偏移）
bytes     key blocks：每块 4 字节类型(2=zlib) + 4 字节 adler32 + zlib 流；
          解压后为「uint64 记录偏移 + 键文本 + NUL」序列
uint64×4  num_record_blocks, num_entries, record_block_info 大小, 记录块总字节数
bytes     record block info：每块「uint64 压缩大小(含 8 字节块头), uint64 解压大小」，未压缩
bytes     record blocks：同样 8 字节块头 + zlib 流；解压后拼接即是记录区，
          每条记录 = 「HTML 正文 + NUL」（词头在 key block 里，不在正文里）
```

- 校验：key 条数必须等于 `num_entries`；`.mdx` 文件长度必须等于「记录区起点 + 记录块总字节数」，不对就报错，不会写出半截索引。
- 记录块逐块解压（英汉大词典解压后约 170 MB），不会整本读进内存。

## 索引结构（SQLite）

```sql
CREATE TABLE entries (
    source   TEXT NOT NULL,          -- 'etymology' | 'comprehensive'
    title    TEXT NOT NULL,          -- 显示书名
    headword TEXT NOT NULL,          -- 书里的原始写法（可能是原形：granted -> grant）
    norm     TEXT NOT NULL,          -- normalize_headword(headword)
    ipa      TEXT NOT NULL DEFAULT '',  -- 音标，如 /ˌkɒntrɪˈbjuːʃən/
    body     TEXT NOT NULL           -- 纯文本正文（已剥离 HTML/导航/重复词头）
);
CREATE INDEX entries_lookup ON entries(norm, source);
-- 可选：牛津高阶（OALD）风格的英/美音标表（旧索引可以没有这张表）
CREATE TABLE phonetics (
    norm     TEXT PRIMARY KEY,       -- normalize_headword(headword)
    headword TEXT NOT NULL,          -- 书里的原始写法
    uk       TEXT NOT NULL DEFAULT '',  -- 英式，如 /ˈʃedjuːl/
    us       TEXT NOT NULL DEFAULT '',  -- 美式，如 /ˈskedʒuːl/
    title    TEXT NOT NULL DEFAULT ''   -- 来源书名
);
CREATE TABLE meta (key TEXT PRIMARY KEY, value TEXT NOT NULL);   -- schema=2、entries.*、source.<book> 等
```

- `body` 由 `html_to_text()` 生成：去 `<link>/<script>/<style>/<img>`、去欧路自带的 `回到顶部`/`n.|` 跳转链接、去 `<div class="hg">` 词头块与重复的 `syllabified` 连字符词头、块级标签换行、解实体、压空白；单条上限 1200/2600 字符（超长按行截断并加 `…`）。
- `ipa` 取 `<span class="pr">`，**按嵌套 span 深度取完整文本**（`<span class="pr">ˌkɒntrɪˈbjuːʃ<span class="i">ə</span>n</span>` → `/ˌkɒntrɪˈbjuːʃən/`），最多保留英/美两条。
- `phonetics` 表来自可选的牛津高阶（文件名含 `oaldpe` 或 `牛津高阶`）：每侧只读**第一个** `<div class="phons_br">` / `<div class="phons_n_am">`（老版本叫 `phons_am`）里的 `<span class="phon">` 朗读，词条后半段动词变位表（`schedules`/`scheduled`/`scheduling`）的读音块不会混进来；同 `norm` 取第一条有音标的词条，后续同形词只补空缺的一侧。

## 查询规则（C++ `src/dictionary/eudic.*`）

- `normalizeKey()` 与工具里的 `normalize_headword()` 是同一条规则：ASCII 小写、丢弃标点与空白、保留非 ASCII。词库是 `StripKey="Yes"`，所以 `take for granted` 与 `Take for Granted.` 等价。
- 候选顺序：原词 → 屈折回落（`-ies/-ied → -y`、`-es`、`-s`、`-ing`、`-ed`、`-d`、`-ly`，每个还试一次补回词尾 `e`）。所以 `granted` 会命中 `grant`，命中后浮窗书名行会显示书里真正的词头（`英汉大词典（第2版） · grant`）。
- 同一 `norm` 下优先大小写完全一致的词头，其次取正文最长的条目。
- 只读打开，`winsqlite3.dll` 动态加载（与 `src/storage/learning.cpp` 同一套做法）；查询结果按词缓存 64 条。
- 降级：索引文件不存在、版本不对、打开失败都只是"查不到"，词典区不显示，查询与浮窗其余部分不受影响。

## 音标来源顺序（英式 / 美式）

1. `phonetics` 表（牛津高阶）的 `uk` / `us`，按 `lookupCandidates()` 的屈折候选查；
2. 没有该词时，取欧路两本书的 IPA（优先英汉大词典），用 `splitIpaPair()` 按 `;` 拆成英/美（`/ɡrɑːnt; ɡrænt/` → 英 `/ɡrɑːnt/`、美 `/ɡrænt/`），只有一条时两侧相同；
3. 再回落到 `dictionary.json` 的 `ipa` 字段（同样按第 2 步拆分）；
4. 都没有时两侧音标文字为空，浮窗/生词本仍显示 `英 🔊` / `美 🔊` 按钮可朗读。

## 测试与样本数据

- `tools/make_eudic_fixture.py` 生成 `tests/fixtures/eudic-sample.db`（自造词条，schema 与工具输出一致）；
- `tests/eudic_tests.cpp` 用该 fixture 验证规范化、候选、查询、缓存、缺失降级，以及 `phonetics()` 英/美音标表与 `splitIpaPair()` 回落；
- `tests/test_eudic_import.py` 在临时目录里**现场合成**一个 MDX 2.0 文件，验证 HTML 清理、音标提取、英/美音标对抽取（忽略动词变位表）、长度截断、书名识别、索引写入与重复导入。
- 真实词库内容、`%APPDATA%` 下的索引文件都不进仓库（`.gitignore` 只放行 `tests/fixtures/eudic-sample.db`）。
