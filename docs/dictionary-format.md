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
