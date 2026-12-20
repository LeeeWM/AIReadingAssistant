# 取词与纠错体验对照

Windows 原生窗口，深色主题，100% 缩放。首组三项分别用测试场景 13、10、1，不载入私人词典。迷你结果尺寸均设为 360×574，浮窗 340×542。

| 场景 | 修改前 | 修改后 |
| --- | --- | --- |
| 同样的五条最近查词 | ![旧的迷你窗口](images/round6/mini-before.png) | ![新的迷你窗口](images/round6/mini-after.png) |
| 输入 trying 并展开同一段原句 | ![旧的原句框](images/round6/context-before.png) | ![新的原句框](images/round6/context-after.png) |
| 同一句里的 trying | ![原浮窗](images/round6/result-before.png) | ![带编辑入口的浮窗](images/round6/result-after.png) |

## 验收时可以试的三个操作

1. 点左上角的 trying，输入 Persistent。按 Esc 后原结果仍在同一位置。再次编辑并回车，原位显示新结果。
2. 在有干扰线的英文图上取词。低置信度候选先选中，核对后再查。
3. 在白底空图上取词。输入框可直接打字，最近查询仍可点。

| 就地编辑 | 候选待确认 | 没有识别到文字 |
| --- | --- | --- |
| ![原位输入](images/round6/editing.png) | ![待确认的候选](images/round6/uncertain.png) | ![空白图片提示](images/round6/no-text.png) |

用 `python scripts/lookup_smoke.py --shots build/lookup-review` 可重现前三组修改后的界面和就地编辑。最后两张来自本地引擎的构造图片实测。

## 识别出的词如何修正

在英文图片 `Her persistent efforts finally paid off.` 上按取词键，确认词头标明 OCR。点左上角，把 persistent 换成 consistent 后回车。在「查看原句」中核对目标已经替换。截图采用同一段构造文字和本地模型，无私人词典。

| 指针取词 | 编辑时预览 | 重新查询并查看原句 |
| --- | --- | --- |
| ![图片识别](images/round6/ocr-result.png) | ![修改词头](images/round6/ocr-edit.png) | ![修正后](images/round6/ocr-corrected.png) |

## 想自己指定识别范围

打开迷你窗口，点「框选识别」，拖动框住 for granted。松开后核对输入框里的完整短语。按 Enter 才会查询。下面仅展示构造词组附近的边框和助手窗口。

| 拖动过程 | 回填待确认 |
| --- | --- |
| ![框选范围](images/round6/region-drag.png) | ![核对短语](images/round6/region.png) |

## 原句纠错与词典例句

同一张英文图片里，干扰线让 persistent 变成 persist@nt。下表两次都在确认框里改回 persistent。修改后，助手保留「Her persistent efforts finally paid off.」的语境，结果能解释这里的词义和整句。第二组使用仓库构造词典中的 trying，窗口同为 340×542，滚到末尾比较英文例句与中文译文的位置。

| 对照内容 | 修改前 | 修改后 |
| --- | --- | --- |
| 低分候选修正后的结果 | ![只查单词](images/round6/uncertain-before.png) | ![结合原句](images/round6/uncertain-after.png) |
| 窄窗中的英汉例句 | ![原先例句粘连](images/round6/dict-before.png) | ![中英文分行](images/round6/dict-after.png) |

将 `She saw him duck as a ducl flew past.` 的 ducl 改为 duck，只有第二处随输入变化。手动编辑原句会停止联动。收起原句可单独查词。

![两处相同单词的纠错预览](images/round6/ocr-draft.png)
