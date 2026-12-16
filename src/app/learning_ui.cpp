#include "app/learning_ui.h"
#include "core/selection.h"
#include <commdlg.h>
#include <algorithm>
#include <cwctype>
#include <string>
#include <vector>

namespace reader::app {
namespace {
constexpr wchar_t kClass[] = L"ReadingAssistantLearning";
constexpr int kMargin = 14;
enum Id {
    IDC_CHECK_HISTORY = 2001, IDC_CHECK_SENTENCE, IDC_CHECK_CACHE,
    IDC_VIEW_VOCAB, IDC_VIEW_HISTORY, IDC_SEARCH, IDC_LIST, IDC_DETAIL, IDC_NOTE,
    IDC_SAVE_NOTE, IDC_DELETE, IDC_CLEAR, IDC_EXPORT, IDC_CLOSE, IDC_STATUS, IDC_EXPLAIN
};

std::wstring wide(const std::string& text) {
    try { return fromUtf8(text); } catch (...) { return {}; }
}
std::string narrow(const std::wstring& text) {
    try { return utf8(text); } catch (...) { return {}; }
}
std::wstring lower(std::wstring value) {
    for (auto& c : value) c = static_cast<wchar_t>(towlower(c));
    return value;
}
std::wstring firstLine(const std::string& text) {
    std::wstring value = wide(text);
    const auto newline = value.find_first_of(L"\r\n");
    if (newline != std::wstring::npos) value.resize(newline);
    return value;
}
std::wstring getText(HWND control) {
    const int length = GetWindowTextLengthW(control);
    std::wstring text(static_cast<size_t>(length) + 1, L'\0');
    if (length > 0) GetWindowTextW(control, text.data(), length + 1);
    text.resize(static_cast<size_t>(length));
    return text;
}
std::string modeLabel(const std::string& mode) {
    if (mode == "word") return "单词";
    if (mode == "phrase") return "短语";
    if (mode == "sentence") return "句子";
    if (mode == "nuance") return "文学细读";
    if (mode == "concept") return "学术概念";
    return mode;
}
} // namespace

LearningWindow::LearningWindow(HINSTANCE instance, HWND owner, storage::LearningStore* store,
                               const dictionary::Lexicon* lexicon)
    : instance_(instance), owner_(owner), store_(store), lexicon_(lexicon) {}

LearningWindow::~LearningWindow() {
    if (font_) DeleteObject(font_);
    if (fontSmall_) DeleteObject(fontSmall_);
    if (hwnd_) DestroyWindow(hwnd_);
}

bool LearningWindow::create() {
    if (hwnd_) return true;
    WNDCLASSEXW wc{sizeof(WNDCLASSEXW)};
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = &LearningWindow::proc;
    wc.hInstance = instance_;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    wc.lpszClassName = kClass;
    RegisterClassExW(&wc);
    hwnd_ = CreateWindowExW(WS_EX_APPWINDOW, kClass, L"生词本与历史", WS_OVERLAPPEDWINDOW,
                            CW_USEDEFAULT, CW_USEDEFAULT, 860, 620, owner_, nullptr, instance_, this);
    if (!hwnd_) return false;
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    const int dpi = GetDpiForWindow(hwnd_);
    font_ = CreateFontW(-MulDiv(14, dpi ? dpi : 96, 96), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                        DEFAULT_PITCH | FF_DONTCARE, L"Microsoft YaHei UI");
    fontSmall_ = CreateFontW(-MulDiv(12, dpi ? dpi : 96, 96), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                             DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                             DEFAULT_PITCH | FF_DONTCARE, L"Microsoft YaHei UI");
    auto control = [&](const wchar_t* cls, const wchar_t* text, DWORD style, int id) {
        HWND h = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 10, 10,
                                 hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), instance_, nullptr);
        if (h) SendMessageW(h, WM_SETFONT, WPARAM(cls == std::wstring_view(L"BUTTON") ||
                                                 cls == std::wstring_view(L"EDIT") ||
                                                 cls == std::wstring_view(L"LISTBOX") ? font_ : fontSmall_), TRUE);
        return h;
    };
    control(L"BUTTON", L"开启查询历史", BS_AUTOCHECKBOX, IDC_CHECK_HISTORY);
    control(L"BUTTON", L"保存原句到生词本", BS_AUTOCHECKBOX, IDC_CHECK_SENTENCE);
    control(L"BUTTON", L"启用结果缓存", BS_AUTOCHECKBOX, IDC_CHECK_CACHE);
    control(L"STATIC",
            L"说明：默认不保存查询历史与结果缓存。开启历史后，本机会记录所选词、语境、模式和完整解释；"
            L"关闭或清空后可随时删除。生词本只在你点击“收藏”时写入，可不保存原句。",
            SS_LEFT, IDC_EXPLAIN);
    control(L"STATIC", L"", SS_LEFT, IDC_STATUS);
    control(L"BUTTON", L"生词本", BS_PUSHBUTTON, IDC_VIEW_VOCAB);
    control(L"BUTTON", L"历史", BS_PUSHBUTTON, IDC_VIEW_HISTORY);
    control(L"EDIT", L"", ES_AUTOHSCROLL, IDC_SEARCH);
    control(L"LISTBOX", L"", LBS_NOTIFY | WS_VSCROLL | WS_BORDER, IDC_LIST);
    control(L"EDIT", L"", ES_MULTILINE | ES_READONLY | WS_VSCROLL | WS_BORDER, IDC_DETAIL);
    control(L"EDIT", L"", ES_MULTILINE | ES_WANTRETURN | WS_VSCROLL | WS_BORDER, IDC_NOTE);
    control(L"BUTTON", L"保存备注", BS_PUSHBUTTON, IDC_SAVE_NOTE);
    control(L"BUTTON", L"删除", BS_PUSHBUTTON, IDC_DELETE);
    control(L"BUTTON", L"清空", BS_PUSHBUTTON, IDC_CLEAR);
    control(L"BUTTON", L"导出 CSV", BS_PUSHBUTTON, IDC_EXPORT);
    control(L"BUTTON", L"关闭", BS_PUSHBUTTON, IDC_CLOSE);
    refreshSettings();
    layout();
    refreshList();
    return true;
}

int LearningWindow::sc(int v) const {
    const UINT dpi = hwnd_ ? GetDpiForWindow(hwnd_) : 96;
    return MulDiv(v, dpi ? int(dpi) : 96, 96);
}

void LearningWindow::layout() {
    if (!hwnd_) return;
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    const int w = rc.right, h = rc.bottom, m = sc(kMargin), gap = sc(8);
    int y = m;
    auto place = [&](int id, int x, int top, int width, int height) {
        if (HWND child = GetDlgItem(hwnd_, id))
            SetWindowPos(child, nullptr, x, top, std::max(1, width), std::max(1, height), SWP_NOZORDER);
    };
    const int checkW = std::max(sc(150), (w - 2 * m - 2 * gap) / 3);
    place(IDC_CHECK_HISTORY, m, y, checkW, sc(24));
    place(IDC_CHECK_SENTENCE, m + checkW + gap, y, checkW, sc(24));
    place(IDC_CHECK_CACHE, m + 2 * (checkW + gap), y, checkW, sc(24));
    y += sc(30);
    place(IDC_EXPLAIN, m, y, w - 2 * m, sc(38));
    y += sc(42);
    place(IDC_STATUS, m, y, w - 2 * m, sc(22));
    y += sc(28);
    const int btnW = sc(76), btnH = sc(28);
    place(IDC_VIEW_VOCAB, m, y, btnW, btnH);
    place(IDC_VIEW_HISTORY, m + btnW + gap, y, btnW, btnH);
    const int searchW = std::min(sc(260), std::max(sc(120), w - 2 * m - 2 * btnW - 2 * gap));
    place(IDC_SEARCH, m + 2 * (btnW + gap), y, searchW, btnH);
    y += btnH + gap;
    const int noteH = sc(82), actionH = sc(30);
    const int listW = std::max(sc(220), (w - 2 * m - gap) * 42 / 100);
    const int detailW = w - 2 * m - gap - listW;
    const int contentH = std::max(sc(160), h - y - noteH - actionH - 3 * gap - m);
    place(IDC_LIST, m, y, listW, contentH);
    place(IDC_DETAIL, m + listW + gap, y, detailW, contentH);
    y += contentH + gap;
    place(IDC_NOTE, m, y, w - 2 * m, noteH);
    y += noteH + gap;
    const int right = w - m;
    place(IDC_CLOSE, right - btnW, y, btnW, actionH);
    place(IDC_EXPORT, right - 2 * btnW - gap, y, sc(92), actionH);
    place(IDC_CLEAR, right - 2 * btnW - gap - sc(76) - gap, y, sc(76), actionH);
    place(IDC_DELETE, right - 2 * btnW - gap - 2 * sc(76) - 2 * gap, y, sc(76), actionH);
    place(IDC_SAVE_NOTE, m, y, sc(92), actionH);
}

void LearningWindow::refreshSettings() {
    if (!hwnd_ || !store_) return;
    const auto settings = store_->settings();
    CheckDlgButton(hwnd_, IDC_CHECK_HISTORY, settings.historyEnabled ? BST_CHECKED : BST_UNCHECKED);
    CheckDlgButton(hwnd_, IDC_CHECK_SENTENCE, settings.saveSentence ? BST_CHECKED : BST_UNCHECKED);
    CheckDlgButton(hwnd_, IDC_CHECK_CACHE, settings.cacheEnabled ? BST_CHECKED : BST_UNCHECKED);
}

void LearningWindow::setStatus(const std::wstring& text) {
    if (HWND control = GetDlgItem(hwnd_, IDC_STATUS)) SetWindowTextW(control, text.c_str());
}

void LearningWindow::refresh() {
    if (!hwnd_ || !IsWindowVisible(hwnd_)) return;
    refreshSettings();
    refreshList();
}

void LearningWindow::show() {
    if (!create()) return;
    refreshSettings();
    refreshList();
    ShowWindow(hwnd_, SW_SHOWNORMAL);
    SetForegroundWindow(hwnd_);
}

int LearningWindow::selectedSourceIndex() const {
    HWND list = GetDlgItem(hwnd_, IDC_LIST);
    if (!list) return -1;
    const int selection = static_cast<int>(SendMessageW(list, LB_GETCURSEL, 0, 0));
    if (selection < 0 || static_cast<size_t>(selection) >= filtered_.size()) return -1;
    return static_cast<int>(filtered_[static_cast<size_t>(selection)]);
}

void LearningWindow::applySearch() {
    refreshList();
}

void LearningWindow::refreshList() {
    if (!hwnd_ || !store_) return;
    HWND list = GetDlgItem(hwnd_, IDC_LIST);
    SendMessageW(list, LB_RESETCONTENT, 0, 0);
    filtered_.clear();
    vocab_ = store_->vocabulary();
    history_ = store_->history();
    const std::wstring query = lower(getText(GetDlgItem(hwnd_, IDC_SEARCH)));
    if (view_ == View::Vocab) {
        for (size_t i = 0; i < vocab_.size(); ++i) {
            const auto& e = vocab_[i];
            std::wstring hay = lower(wide(e.selected + " " + e.answer + " " + e.note + " " + e.definition));
            if (!query.empty() && hay.find(query) == std::wstring::npos) continue;
            filtered_.push_back(i);
            std::wstring row = L"[" + wide(e.created) + L"] " + wide(e.selected);
            const std::wstring meaning = firstLine(e.answer);
            if (!meaning.empty()) row += L" — " + meaning;
            SendMessageW(list, LB_ADDSTRING, 0, LPARAM(row.c_str()));
        }
    } else {
        for (size_t i = 0; i < history_.size(); ++i) {
            filtered_.push_back(i);
            const auto& e = history_[i];
            std::wstring row = L"[" + wide(e.created) + L"] " + wide(e.selected) +
                               L" (" + wide(modeLabel(e.mode)) + L")";
            SendMessageW(list, LB_ADDSTRING, 0, LPARAM(row.c_str()));
        }
    }
    if (!filtered_.empty()) SendMessageW(list, LB_SETCURSEL, 0, 0);
    EnableWindow(GetDlgItem(hwnd_, IDC_SEARCH), view_ == View::Vocab);
    EnableWindow(GetDlgItem(hwnd_, IDC_DELETE), view_ == View::Vocab && !filtered_.empty());
    std::wstring status = view_ == View::Vocab
        ? L"生词本：" + std::to_wstring(vocab_.size()) + L" 条"
        : L"历史记录：" + std::to_wstring(history_.size()) + L" 条";
    if (lexicon_ && lexicon_->size() > 0) {
        const auto& meta = lexicon_->metadata();
        status += L" · 离线词典：" + wide(meta.name) + L" " + wide(meta.version) +
                  (meta.license.empty() ? L"" : L"（" + wide(meta.license) + L"）") +
                  L"，" + std::to_wstring(lexicon_->size()) + L" 条";
    } else {
        status += L" · 未加载离线词典（已省略 IPA 与基础释义；可放置 dictionary.json）";
    }
    setStatus(status);
    refreshDetail();
}

void LearningWindow::refreshDetail() {
    HWND detail = GetDlgItem(hwnd_, IDC_DETAIL);
    HWND note = GetDlgItem(hwnd_, IDC_NOTE);
    const int index = selectedSourceIndex();
    std::wstring text;
    std::wstring noteText;
    bool canNote = false;
    if (index >= 0) {
        if (view_ == View::Vocab && static_cast<size_t>(index) < vocab_.size()) {
            const auto& e = vocab_[static_cast<size_t>(index)];
            text = L"单词 / 短语：" + wide(e.selected) + L"\r\n";
            if (!e.ipa.empty()) text += L"音标：" + wide(e.ipa) + L"\r\n";
            if (!e.partOfSpeech.empty()) text += L"词性：" + wide(e.partOfSpeech) + L"\r\n";
            if (!e.definition.empty()) text += L"词典释义：" + wide(e.definition) + L"\r\n";
            text += L"语境释义：" + wide(e.answer) + L"\r\n";
            if (!e.sentence.empty()) text += L"原句：" + wide(e.sentence) + L"\r\n";
            if (!e.source.empty()) text += L"来源：" + wide(e.source) + L"\r\n";
            text += L"模式：" + wide(modeLabel(e.mode)) + L"\r\n保存时间：" + wide(e.created);
            noteText = wide(e.note);
            canNote = true;
        } else if (view_ == View::History && static_cast<size_t>(index) < history_.size()) {
            const auto& e = history_[static_cast<size_t>(index)];
            text = L"所选内容：" + wide(e.selected) + L"\r\n";
            text += L"模式：" + wide(modeLabel(e.mode)) + L"\r\n";
            text += L"时间：" + wide(e.created) + L"\r\n";
            if (!e.context.empty()) text += L"语境：" + wide(e.context) + L"\r\n";
            text += L"解释：\r\n" + wide(e.answer);
        }
    }
    if (detail) SetWindowTextW(detail, text.c_str());
    if (note) {
        SetWindowTextW(note, noteText.c_str());
        EnableWindow(note, canNote);
    }
    EnableWindow(GetDlgItem(hwnd_, IDC_SAVE_NOTE), canNote);
}

void LearningWindow::saveNote() {
    if (!store_ || view_ != View::Vocab) return;
    const int index = selectedSourceIndex();
    if (index < 0 || static_cast<size_t>(index) >= vocab_.size()) return;
    const std::string id = vocab_[static_cast<size_t>(index)].id;
    const std::string note = narrow(getText(GetDlgItem(hwnd_, IDC_NOTE)));
    if (!store_->updateNote(id, note)) setStatus(L"备注保存失败");
    else refreshList();
}

void LearningWindow::removeSelected() {
    if (!store_ || view_ != View::Vocab) return;
    const int index = selectedSourceIndex();
    if (index < 0 || static_cast<size_t>(index) >= vocab_.size()) return;
    store_->removeVocabulary(vocab_[static_cast<size_t>(index)].id);
    refreshList();
}

void LearningWindow::clearCurrent() {
    if (!store_) return;
    const wchar_t* question = view_ == View::Vocab ? L"清空全部生词本条目？此操作不可撤销。"
                                                   : L"清空全部查询历史？此操作不可撤销。";
    if (MessageBoxW(hwnd_, question, L"阅读助手", MB_YESNO | MB_ICONQUESTION) != IDYES) return;
    if (view_ == View::Vocab) store_->clearVocabulary();
    else store_->clearHistory();
    refreshList();
}

void LearningWindow::exportCurrent() {
    if (!store_) return;
    wchar_t path[MAX_PATH] = L"";
    std::wstring suggested = view_ == View::Vocab ? L"vocabulary.csv" : L"history.csv";
    wcscpy_s(path, suggested.c_str());
    OPENFILENAMEW ofn{sizeof(OPENFILENAMEW)};
    ofn.hwndOwner = hwnd_;
    ofn.lpstrFilter = L"CSV 文件 (*.csv)\0*.csv\0所有文件 (*.*)\0*.*\0";
    ofn.lpstrFile = path;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrDefExt = L"csv";
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
    if (!GetSaveFileNameW(&ofn)) return;
    std::string error;
    if (store_->exportFile(view_ == View::Vocab, path, &error))
        MessageBoxW(hwnd_, (L"已导出：" + std::wstring(path)).c_str(), L"阅读助手", MB_OK | MB_ICONINFORMATION);
    else
        MessageBoxW(hwnd_, (L"导出失败：" + wide(error)).c_str(), L"阅读助手", MB_OK | MB_ICONWARNING);
}

LRESULT CALLBACK LearningWindow::proc(HWND hwnd, UINT msg, WPARAM w, LPARAM l) {
    LearningWindow* self{};
    if (msg == WM_NCCREATE) {
        self = reinterpret_cast<LearningWindow*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    } else {
        self = reinterpret_cast<LearningWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (!self) return DefWindowProcW(hwnd, msg, w, l);
    return self->handle(msg, w, l);
}

LRESULT LearningWindow::handle(UINT msg, WPARAM w, LPARAM l) {
    switch (msg) {
    case WM_SIZE:
        layout();
        return 0;
    case WM_CLOSE:
        ShowWindow(hwnd_, SW_HIDE);
        return 0;
    case WM_COMMAND: {
        const int id = LOWORD(w);
        const int code = HIWORD(w);
        if (id == IDC_CHECK_HISTORY && code == BN_CLICKED) {
            const bool on = IsDlgButtonChecked(hwnd_, IDC_CHECK_HISTORY) == BST_CHECKED;
            if (on) MessageBoxW(hwnd_,
                L"开启历史记录后，所选词、语境、模式和完整解释会保存在本机学习数据库，\n"
                L"便于回看、搜索和导出。可随时在此清空历史或关闭记录。",
                L"历史记录说明", MB_OK | MB_ICONINFORMATION);
            if (store_ && !store_->setHistoryEnabled(on)) {
                refreshSettings();
                setStatus(L"设置保存失败");
            }
        } else if (id == IDC_CHECK_SENTENCE && code == BN_CLICKED) {
            if (store_) store_->setSaveSentence(IsDlgButtonChecked(hwnd_, IDC_CHECK_SENTENCE) == BST_CHECKED);
        } else if (id == IDC_CHECK_CACHE && code == BN_CLICKED) {
            if (store_) store_->setCacheEnabled(IsDlgButtonChecked(hwnd_, IDC_CHECK_CACHE) == BST_CHECKED);
        } else if (id == IDC_VIEW_VOCAB) {
            view_ = View::Vocab;
            refreshList();
        } else if (id == IDC_VIEW_HISTORY) {
            view_ = View::History;
            refreshList();
        } else if (id == IDC_SEARCH && code == EN_CHANGE) {
            if (!filling_) refreshList();
        } else if (id == IDC_LIST && (code == LBN_SELCHANGE || code == LBN_DBLCLK)) {
            refreshDetail();
        } else if (id == IDC_SAVE_NOTE) {
            saveNote();
        } else if (id == IDC_DELETE) {
            removeSelected();
        } else if (id == IDC_CLEAR) {
            clearCurrent();
        } else if (id == IDC_EXPORT) {
            exportCurrent();
        } else if (id == IDC_CLOSE) {
            ShowWindow(hwnd_, SW_HIDE);
        }
        return 0;
    }
    default: break;
    }
    return DefWindowProcW(hwnd_, msg, w, l);
}
} // namespace reader::app
