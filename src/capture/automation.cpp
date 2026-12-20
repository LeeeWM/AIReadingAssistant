#include "capture/automation.h"
#include "capture/hover.h"
#include <objbase.h>
#include <tlhelp32.h>
#include <oleauto.h>
#include <uiautomation.h>
#include <wrl/client.h>
#include <algorithm>
#include <cmath>
#include <cwctype>
#include <optional>

namespace reader {
namespace {
using Microsoft::WRL::ComPtr;
using Range = IUIAutomationTextRange;
using Element = IUIAutomationElement;
constexpr auto start = TextPatternRangeEndpoint_Start;
constexpr auto end = TextPatternRangeEndpoint_End;
constexpr int neighborhood = 640;

struct BStr {
    BSTR value{};
    ~BStr() { SysFreeString(value); }
    View view() const { return value ? View(value, SysStringLen(value)) : View{}; }
};
std::optional<Text> read(Range* range, int limit) {
    BStr text;
    if (FAILED(range->GetText(limit, &text.value))) return {};
    return Text(text.view());
}

RECT coordinates(Range* range) {
    SAFEARRAY* boxes{};
    RECT rect{};
    if (SUCCEEDED(range->GetBoundingRectangles(&boxes)) && boxes) {
        double* values{};
        if (SafeArrayGetDim(boxes) == 1 && SafeArrayGetElemsize(boxes) == sizeof(double) &&
            SUCCEEDED(SafeArrayAccessData(boxes, reinterpret_cast<void**>(&values)))) {
            for (ULONG i = 0; i + 3 < boxes->rgsabound[0].cElements; i += 4) {
                const auto* r = values + i;
                if (!(r[2] > 0 && r[3] > 0 && r[2] < 100000 && r[3] < 100000 &&
                      std::abs(r[0]) < 100000 && std::abs(r[1]) < 100000)) continue;
                RECT part{LONG(r[0]), LONG(r[1]), LONG(r[0]+r[2]), LONG(r[1]+r[3])};
                if (IsRectEmpty(&rect)) rect = part;
                else UnionRect(&rect, &rect, &part);
            }
            SafeArrayUnaccessData(boxes);
        }
        SafeArrayDestroy(boxes);
    }
    return rect;
}

// The two pieces are grown from the actual endpoints, never from a string search.
struct Piece { Text text; ComPtr<Range> range; bool clipped{}; };
std::optional<Piece> side(Range* selected, bool left) {
    Piece piece;
    auto inner = left ? end : start;
    auto outer = left ? start : end;
    int moved{};
    if (FAILED(selected->Clone(&piece.range)) || !piece.range ||
        FAILED(piece.range->MoveEndpointByRange(inner, selected, outer)) ||
        FAILED(piece.range->MoveEndpointByUnit(outer, TextUnit_Character,
                                               left ? -neighborhood : neighborhood, &moved))) return {};
    auto content = read(piece.range.Get(), 2*neighborhood+1);
    if (!content || content->size() > 2*neighborhood) return {};
    piece.clipped = std::abs(moved) >= neighborhood;
    piece.text = std::move(*content);
    return piece;
}

Capture fromRange(Range* range, bool selectionOnly) {
    auto actual = read(range, int(maxSelectedBytes + 1));
    if (!actual) return {{Issue::Unsupported}};
    Capture result{bare(*actual)};
    if (!result.selection) return result;
    result.rect = coordinates(range);
    if (selectionOnly) return result;
    auto before = side(range, true);
    auto after = side(range, false);
    if (!before || !after) return result;
    ComPtr<Range> joined;
    if (FAILED(before->range->Clone(&joined)) || !joined ||
        FAILED(joined->MoveEndpointByRange(end, after->range.Get(), end))) return result;
    Text context = before->text + *actual + after->text;
    auto check = read(joined.Get(), int(context.size()+1));
    if (!check) return result;
    if (*check != context) {
        // WebView2 can return a shorter joined range than its pieces at trailing UI nodes.
        // Keep it only when it is an exact prefix that still covers the full selection.
        if (check->size() > context.size() ||
            View(*check) != View(context).substr(0, check->size()) ||
            check->size() < before->text.size() + actual->size()) return result;
        context = *check;
    }
    result.verifiedRange = true;
    result.before = before->text.size();
    result.after = context.size() - result.before - actual->size();
    auto located = locate(*actual, context, {result.before, result.before + actual->size()},
                          before->clipped, after->clipped);
    if (located) result.selection = std::move(located);
    return result;
}

bool sensitive(Element* item, CONTROLTYPEID type) {
    BOOL password{};
    if (FAILED(item->get_CurrentIsPassword(&password)) || password) return true;
    if (type != UIA_EditControlTypeId && type != UIA_ComboBoxControlTypeId) return false;
    BStr id, name, properties;
    item->get_CurrentAutomationId(&id.value);
    item->get_CurrentName(&name.value);
    item->get_CurrentAriaProperties(&properties.value);
    Text metadata = Text(id.view()) + L" " + Text(name.view()) + L" " + Text(properties.view());
    for (auto& c : metadata) c = static_cast<wchar_t>(towlower(c));
    for (View flag : {L"password", L"passcode", L"one-time-code", L"otp", L"cc-number",
                      L"card number", L"cc-csc", L"cvv", L"cvc", L"secret", L"密码", L"验证码",
                      L"银行卡", L"信用卡", L"安全码", L"密钥"}) {
        if (metadata.find(flag) != Text::npos) return true;
    }
    return false;
}

bool belongs(HWND window, HWND source) {
    return !window || window == source || GetAncestor(window, GA_ROOT) == source;
}

DWORD parentProcess(DWORD pid) {
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return 0;
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    DWORD parent{};
    if (Process32FirstW(snapshot, &entry)) {
        do {
            if (entry.th32ProcessID == pid) { parent = entry.th32ParentProcessID; break; }
        } while (Process32NextW(snapshot, &entry));
    }
    CloseHandle(snapshot);
    return parent;
}

// WinUI WebView2 hosts (e.g. Rodel Reader) place the browser in a separate child process whose
// top-level Chrome_WidgetWin_1 is not an HWND ancestor of the host window.
bool relatedBrowserWindow(HWND candidate, HWND source, DWORD hostPid) {
    if (!candidate || candidate == source || !IsWindowVisible(candidate)) return false;
    wchar_t cls[128]{};
    if (!GetClassNameW(candidate, cls, 128) || std::wstring_view(cls) != L"Chrome_WidgetWin_1")
        return false;
    DWORD pid{};
    GetWindowThreadProcessId(candidate, &pid);
    return pid && pid != hostPid && parentProcess(pid) == hostPid;
}

HWND findBrowserWindow(HWND source, DWORD hostPid) {
    struct Context { HWND source; DWORD pid; HWND found; } ctx{source, hostPid, nullptr};
    EnumWindows([](HWND window, LPARAM param) -> BOOL {
        auto* ctx = reinterpret_cast<Context*>(param);
        if (!relatedBrowserWindow(window, ctx->source, ctx->pid)) return TRUE;
        ctx->found = window;
        return FALSE;
    }, reinterpret_cast<LPARAM>(&ctx));
    return ctx.found;
}

bool focusedIn(IUIAutomation* automation, HWND providerRoot, ComPtr<Element>& out) {
    VARIANT value;
    VariantInit(&value);
    value.vt = VT_BOOL;
    value.boolVal = VARIANT_TRUE;
    ComPtr<Element> root;
    ComPtr<IUIAutomationCondition> hasFocus;
    return SUCCEEDED(automation->ElementFromHandle(providerRoot, &root)) && root &&
           SUCCEEDED(automation->CreatePropertyCondition(UIA_HasKeyboardFocusPropertyId, value,
                                                         &hasFocus)) && hasFocus &&
           SUCCEEDED(root->FindFirst(TreeScope_Subtree, hasFocus.Get(), &out)) && out;
}

Capture inspectFocused(IUIAutomation* automation, Element* focused, HWND source,
                       HWND providerRoot, CaptureInfo& info) {
    if (GetForegroundWindow() != source) return {{Issue::Switched}};
    ComPtr<IUIAutomationTreeWalker> walker;
    if (FAILED(automation->get_RawViewWalker(&walker)) || !walker) return {{Issue::Unsupported}};

    ComPtr<IUIAutomationTextPattern> pattern;
    bool sameWindow = false, foundEdit = false;
    ComPtr<Element> current = focused;
    for (int depth = 0; current && depth < 32; ++depth) {
        CONTROLTYPEID type{};
        UIA_HWND native{};
        if (FAILED(current->get_CurrentControlType(&type)) ||
            FAILED(current->get_CurrentNativeWindowHandle(&native))) return {{Issue::Unsupported}};
        auto window = reinterpret_cast<HWND>(native);
        if (depth == 0) info.focused = type;
        if (!belongs(window, providerRoot)) {
            info.cause = SwitchCause::Owner;
            return {{Issue::Switched}};
        }
        if (sensitive(current.Get(), type)) return {{Issue::Protected}};
        if (type == UIA_DocumentControlTypeId) {
            BStr title, cls;
            current->get_CurrentName(&title.value);
            current->get_CurrentClassName(&cls.value);
            Text id = Text(title.view()) + L" " + Text(cls.view());
            for (auto& c : id) c = static_cast<wchar_t>(towlower(c));
            info.pdf |= id.find(L".pdf") != Text::npos || id.starts_with(L"pdf document") ||
                        id.find(L"pdfroot") != Text::npos || id.find(L"pdf-viewer") != Text::npos;
        }
        if (!pattern && !foundEdit) {
            current->GetCurrentPatternAs(UIA_TextPatternId, IID_PPV_ARGS(&pattern));
            if (pattern) info.provider = type;
            if (type == UIA_EditControlTypeId) foundEdit = true;
        }
        if (window) {
            sameWindow = true;
            if (pattern || foundEdit || window == source) break;
        }
        ComPtr<Element> parent;
        if (FAILED(walker->GetParentElement(current.Get(), &parent))) break;
        current = std::move(parent);
    }
    if (!sameWindow || !pattern) return {{Issue::Unsupported}};
    if (GetForegroundWindow() != source) return {{Issue::Switched}};
    ComPtr<IUIAutomationTextRangeArray> ranges;
    if (FAILED(pattern->GetSelection(&ranges)) || !ranges) return {{Issue::Unsupported}};
    int count{};
    if (FAILED(ranges->get_Length(&count))) return {{Issue::Unsupported}};
    info.ranges = count;
    if (!count) return {{Issue::Empty}};
    if (count != 1) return {{Issue::Multiple}};
    ComPtr<Range> range;
    if (FAILED(ranges->GetElement(0, &range)) || !range) return {{Issue::Unsupported}};
    int length{};
    if (SUCCEEDED(range->CompareEndpoints(start, range.Get(), end, &length)) && !length)
        return {{Issue::Empty}};
    if (unsafeDocument(info)) return {{Issue::UntrustedDocument}};
    ComPtr<Element> enclosing;
    if (SUCCEEDED(range->GetEnclosingElement(&enclosing)) && enclosing) {
        if (FAILED(enclosing->get_CurrentControlType(&info.enclosing))) return {{Issue::Unsupported}};
        if (sensitive(enclosing.Get(), info.enclosing)) return {{Issue::Protected}};
    }
    // Chromium may grow an Edit's text range beyond the field into unrelated form labels.
    auto result = fromRange(range.Get(), selectionOnlyRange(foundEdit, info.provider, info.enclosing));

    ComPtr<Element> stillFocused;
    BOOL same{};
    const bool refocused = providerRoot == source
        ? SUCCEEDED(automation->GetFocusedElement(&stillFocused)) && stillFocused
        : focusedIn(automation, providerRoot, stillFocused);
    if (!refocused ||
        FAILED(automation->CompareElements(focused, stillFocused.Get(), &same)) || !same) {
        info.cause = SwitchCause::Focus;
        return {{Issue::Switched}};
    }
    if (result.selection) {
        // Reject an edit or a new selection that raced retrieval, even for duplicate words.
        ComPtr<IUIAutomationTextRangeArray> latest;
        ComPtr<Range> lastRange;
        int a{}, b{};
        if (FAILED(pattern->GetSelection(&latest)) || !latest ||
            FAILED(latest->get_Length(&count)) || count != 1 ||
            FAILED(latest->GetElement(0, &lastRange)) || !lastRange ||
            FAILED(range->CompareEndpoints(start, lastRange.Get(), start, &a)) ||
            FAILED(range->CompareEndpoints(end, lastRange.Get(), end, &b)) || a || b ||
            read(lastRange.Get(), int(maxSelectedBytes+1)) != result.selection.snapshot.selected) {
            info.cause = SwitchCause::Selection;
            return {{Issue::Switched}};
        }
    }
    return result;
}

struct HoverProbe {
    Capture capture;
};

HoverProbe fromPointRange(Range* point, bool editOnly, POINT cursor) {
    ComPtr<Range> whole;
    if (FAILED(point->Clone(&whole)) || !whole) return {{Issue::Unsupported}};
    int leftMoved{}, rightMoved{};
    if (FAILED(whole->MoveEndpointByUnit(start, TextUnit_Character, -neighborhood, &leftMoved)) ||
        FAILED(whole->MoveEndpointByUnit(end, TextUnit_Character, neighborhood, &rightMoved)))
        return {{Issue::Unsupported}};
    auto context = read(whole.Get(), 2*neighborhood + 256);
    if (!context || context->size() > size_t(2*neighborhood + 256)) return {{Issue::Unsupported}};
    ComPtr<Range> prefix;
    if (FAILED(whole->Clone(&prefix)) || !prefix ||
        FAILED(prefix->MoveEndpointByRange(end, point, start))) return {{Issue::Unsupported}};
    auto left = read(prefix.Get(), int(neighborhood + 128));
    if (!left || left->size() > context->size()) return {{Issue::Unsupported}};
    const size_t offset = left->size();
    auto word = hoverWordAt(*context, offset);
    if (!word) return {{Issue::Empty}};
    const bool leftClipped = -leftMoved >= neighborhood;
    const bool rightClipped = rightMoved >= neighborhood;

    RECT anchor{};
    ComPtr<Range> wordRange;
    if (SUCCEEDED(point->Clone(&wordRange)) && wordRange &&
        SUCCEEDED(wordRange->ExpandToEnclosingUnit(TextUnit_Word)))
        anchor = coordinates(wordRange.Get());
    if (IsRectEmpty(&anchor)) anchor = coordinates(point);
    // Reject a pointer sitting clearly outside the word UIA chose (for example in a margin where
    // the provider still returns the nearest range).
    if (!IsRectEmpty(&anchor)) {
        RECT hitRect = anchor;
        InflateRect(&hitRect, 2, 2);
        if (!PtInRect(&hitRect, cursor)) return {{Issue::Empty}};
    }

    Selection selection = editOnly
        ? bare(View(*context).substr(word->start, word->end - word->start))
        : hoverLocate(*context, offset, leftClipped, rightClipped, true);
    if (selection.issue == Issue::Ok) {
        Capture result{std::move(selection)};
        result.rect = anchor;
        result.verifiedRange = !editOnly;
        result.before = word->start;
        result.after = context->size() - word->end;
        // Only this branch reads a word under the pointer; selection paths stay hover == false.
        result.hover = true;
        result.leftClipped = leftClipped;
        result.rightClipped = rightClipped;
        return {std::move(result)};
    }
    return {{selection.issue}};
}

Capture inspectHoverElement(IUIAutomation* automation, Element* atPoint, HWND source,
                            HWND providerRoot, POINT point, CaptureInfo& info) {
    if (GetForegroundWindow() != source) return {{Issue::Switched}};
    RECT rootRect{};
    if (!GetWindowRect(providerRoot, &rootRect) || !PtInRect(&rootRect, point))
        return {{Issue::Unsupported}};
    ComPtr<Element> focusBefore;
    const bool hadFocus = providerRoot == source
        ? SUCCEEDED(automation->GetFocusedElement(&focusBefore)) && focusBefore
        : focusedIn(automation, providerRoot, focusBefore);
    if (!hadFocus) {
        info.cause = SwitchCause::Focus;
        return {{Issue::Switched}};
    }
    ComPtr<IUIAutomationTreeWalker> walker;
    if (FAILED(automation->get_RawViewWalker(&walker)) || !walker) return {{Issue::Unsupported}};

    ComPtr<IUIAutomationTextPattern> pattern;
    bool sameWindow = false, foundEdit = false;
    ComPtr<Element> current = atPoint;
    for (int depth = 0; current && depth < 32; ++depth) {
        CONTROLTYPEID type{};
        UIA_HWND native{};
        if (FAILED(current->get_CurrentControlType(&type)) ||
            FAILED(current->get_CurrentNativeWindowHandle(&native))) return {{Issue::Unsupported}};
        auto window = reinterpret_cast<HWND>(native);
        if (depth == 0) info.focused = type;
        if (!belongs(window, providerRoot)) {
            info.cause = SwitchCause::Owner;
            return {{Issue::Switched}};
        }
        if (sensitive(current.Get(), type)) return {{Issue::Protected}};
        if (type == UIA_DocumentControlTypeId) {
            BStr title, cls;
            current->get_CurrentName(&title.value);
            current->get_CurrentClassName(&cls.value);
            Text id = Text(title.view()) + L" " + Text(cls.view());
            for (auto& c : id) c = static_cast<wchar_t>(towlower(c));
            info.pdf |= id.find(L".pdf") != Text::npos || id.starts_with(L"pdf document") ||
                        id.find(L"pdfroot") != Text::npos || id.find(L"pdf-viewer") != Text::npos;
        }
        if (!pattern && !foundEdit) {
            current->GetCurrentPatternAs(UIA_TextPatternId, IID_PPV_ARGS(&pattern));
            if (pattern) info.provider = type;
            if (type == UIA_EditControlTypeId) foundEdit = true;
        }
        if (window) {
            sameWindow = true;
            if (pattern || foundEdit || window == providerRoot) break;
        }
        ComPtr<Element> parent;
        if (FAILED(walker->GetParentElement(current.Get(), &parent))) break;
        current = std::move(parent);
    }
    if (!sameWindow || !pattern) return {{Issue::Unsupported}};
    if (GetForegroundWindow() != source) return {{Issue::Switched}};
    ComPtr<Range> pointRange;
    if (FAILED(pattern->RangeFromPoint(point, &pointRange)) || !pointRange)
        return {{Issue::Unsupported}};
    info.ranges = 1;
    if (unsafeDocument(info)) return {{Issue::UntrustedDocument}};
    ComPtr<Element> enclosing;
    if (SUCCEEDED(pointRange->GetEnclosingElement(&enclosing)) && enclosing) {
        if (FAILED(enclosing->get_CurrentControlType(&info.enclosing))) return {{Issue::Unsupported}};
        if (sensitive(enclosing.Get(), info.enclosing)) return {{Issue::Protected}};
    }
    auto probe = fromPointRange(pointRange.Get(),
        selectionOnlyRange(foundEdit, info.provider, info.enclosing), point);

    ComPtr<Element> still;
    BOOL same{};
    const bool refocused = providerRoot == source
        ? SUCCEEDED(automation->GetFocusedElement(&still)) && still
        : focusedIn(automation, providerRoot, still);
    if (!refocused ||
        FAILED(automation->CompareElements(focusBefore.Get(), still.Get(), &same)) || !same) {
        info.cause = SwitchCause::Focus;
        return {{Issue::Switched}};
    }
    if (GetForegroundWindow() != source) return {{Issue::Switched}};
    return std::move(probe.capture);
}

Capture inspectHover(IUIAutomation* automation, HWND source, POINT point, CaptureInfo& info) {
    if (GetForegroundWindow() != source) return {{Issue::Switched}};
    DWORD hostPid{};
    GetWindowThreadProcessId(source, &hostPid);
    ComPtr<Element> hit;
    if (SUCCEEDED(automation->ElementFromPoint(point, &hit)) && hit) {
        UIA_HWND native{};
        if (SUCCEEDED(hit->get_CurrentNativeWindowHandle(&native)) && native) {
            HWND root = GetAncestor(reinterpret_cast<HWND>(native), GA_ROOT);
            if (root == source || relatedBrowserWindow(root, source, hostPid)) {
                CaptureInfo local;
                auto result = inspectHoverElement(automation, hit.Get(), source, root, point, local);
                if (result.selection.issue != Issue::Unsupported) {
                    info = local;
                    return result;
                }
            }
        }
    }
    ComPtr<Element> focused;
    if (SUCCEEDED(automation->GetFocusedElement(&focused)) && focused) {
        auto result = inspectHoverElement(automation, focused.Get(), source, source, point, info);
        if (result.selection.issue != Issue::Unsupported) return result;
    }
    HWND browser = findBrowserWindow(source, hostPid);
    if (browser) {
        ComPtr<Element> inner;
        if (focusedIn(automation, browser, inner)) {
            CaptureInfo local;
            auto nested = inspectHoverElement(automation, inner.Get(), source, browser, point, local);
            if (nested.selection.issue != Issue::Unsupported &&
                nested.selection.issue != Issue::Switched) {
                info = local;
                return nested;
            }
        }
    }
    return {{Issue::Unsupported}};
}

Capture inspect(IUIAutomation* automation, HWND source, CaptureInfo& info) {
    ComPtr<Element> focused;
    if (FAILED(automation->GetFocusedElement(&focused)) || !focused) return {{Issue::Unsupported}};
    auto result = inspectFocused(automation, focused.Get(), source, source, info);
    if (result.selection.issue != Issue::Unsupported) return result;
    DWORD hostPid{};
    GetWindowThreadProcessId(source, &hostPid);
    HWND browser = findBrowserWindow(source, hostPid);
    if (!browser) return result;
    ComPtr<Element> inner;
    if (!focusedIn(automation, browser, inner)) return result;
    CaptureInfo local;
    auto nested = inspectFocused(automation, inner.Get(), source, browser, local);
    if (nested.selection.issue == Issue::Unsupported || nested.selection.issue == Issue::Switched)
        return result;
    info = local;
    return nested;
}
} // namespace

Issue checkRegionControls(HWND source, const RECT& region) {
    if (!source || GetForegroundWindow() != source) return Issue::Switched;
    ComPtr<IUIAutomation> automation;
    if (FAILED(CoCreateInstance(CLSID_CUIAutomation8, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&automation)))) return Issue::Unsupported;
    ComPtr<IUIAutomation2> tuned;
    if (SUCCEEDED(automation.As(&tuned))) {
        tuned->put_ConnectionTimeout(700);
        tuned->put_TransactionTimeout(900);
    }
    // Do not use a PDF provider's possibly shifted text offsets. Only inspect the
    // focused control and controls under the explicit selection for protection.
    const auto check = [](Element* element) {
        CONTROLTYPEID type{};
        if (!element || FAILED(element->get_CurrentControlType(&type))) return Issue::Unsupported;
        return sensitive(element, type) ? Issue::Protected : Issue::Ok;
    };
    ComPtr<Element> focus;
    if (FAILED(automation->GetFocusedElement(&focus))) return Issue::Unsupported;
    const Issue focused = check(focus.Get());
    if (focused != Issue::Ok) return focused;
    const POINT points[] = {
        {(region.left + region.right) / 2, (region.top + region.bottom) / 2},
        {region.left, region.top}, {region.right-1, region.top},
        {region.left, region.bottom-1}, {region.right-1, region.bottom-1}};
    for (const auto point : points) {
        if (GetForegroundWindow() != source) return Issue::Switched;
        ComPtr<Element> control;
        if (FAILED(automation->ElementFromPoint(point, &control))) return Issue::Unsupported;
        const Issue result = check(control.Get());
        if (result != Issue::Ok) return result;
    }
    return GetForegroundWindow() == source ? Issue::Ok : Issue::Switched;
}

bool unsafeDocument(const CaptureInfo& info) {
    // Edge's PDF page groups returned shifted words even when the UIA range round-tripped.
    return info.pdf || (info.focused == UIA_GroupControlTypeId && info.provider == UIA_DocumentControlTypeId);
}

bool shouldRetryHover(Issue issue, bool chromiumSource, bool recentOcr) {
    if (recentOcr && issue != Issue::Switched) return false;
    if (!chromiumSource) return false;
    return issue == Issue::Empty || issue == Issue::Unsupported || issue == Issue::Switched;
}

Capture captureHoverAt(HWND source, POINT point, CaptureInfo* diagnostics, bool recentOcr) {
    if (!source || GetForegroundWindow() != source) return {{Issue::Switched}};
    ComPtr<IUIAutomation> automation;
    if (FAILED(CoCreateInstance(CLSID_CUIAutomation8, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&automation)))) return {{Issue::Unsupported}};
    ComPtr<IUIAutomation2> tuned;
    if (SUCCEEDED(automation.As(&tuned))) {
        tuned->put_ConnectionTimeout(700);
        tuned->put_TransactionTimeout(900);
    }
    CaptureInfo local;
    auto result = inspectHover(automation.Get(), source, point, diagnostics ? *diagnostics : local);
    if (GetForegroundWindow() != source) return {{Issue::Switched}};
    wchar_t cls[64]{};
    const bool chromium = GetClassNameW(source, cls, 64) > 0 &&
                          std::wstring_view(cls) == L"Chrome_WidgetWin_1";
    if (shouldRetryHover(result.selection.issue, chromium, recentOcr)) {
        // One short retry only (no timer, no background polling): gives Chromium time to finish
        // building the accessibility tree after the first UIA call; the pointer never moved.
        Sleep(150);
        if (GetForegroundWindow() != source) return {{Issue::Switched}};
        CaptureInfo retryInfo;
        auto retry = inspectHover(automation.Get(), source, point, retryInfo);
        if (GetForegroundWindow() != source) return {{Issue::Switched}};
        if (retry.selection.issue == Issue::Ok || retry.selection.issue == Issue::Protected ||
            retry.selection.issue == Issue::UntrustedDocument ||
            retry.selection.issue == Issue::Switched) {
            retryInfo.hoverAttempt = true;
            if (diagnostics) *diagnostics = retryInfo;
            return retry;
        }
    }
    if (diagnostics) diagnostics->hoverAttempt = true;
    return result;
}

Capture captureHover(HWND source, CaptureInfo* diagnostics) {
    if (!source || GetForegroundWindow() != source) return {{Issue::Switched}};
    POINT point{};
    if (!GetCursorPos(&point)) return {{Issue::Unsupported}};
    auto result = captureHoverAt(source, point, diagnostics);
    POINT after{};
    if (GetCursorPos(&after) && (after.x != point.x || after.y != point.y))
        return {{Issue::Switched}};
    return result;
}

namespace {
// One implementation behind capture() and captureSelection(): the selection read is the same,
// only the "no selection → read the word under the pointer" fallback is optional.
Capture captureWith(HWND source, CaptureInfo* diagnostics, bool hoverFallback,
                    const POINT* at = nullptr, bool recentOcr = false) {
    if (!source || GetForegroundWindow() != source) return {{Issue::Switched}};
    ComPtr<IUIAutomation> automation;
    if (FAILED(CoCreateInstance(CLSID_CUIAutomation8, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&automation)))) return {{Issue::Unsupported}};
    ComPtr<IUIAutomation2> tuned;
    if (SUCCEEDED(automation.As(&tuned))) {
        tuned->put_ConnectionTimeout(700);
        tuned->put_TransactionTimeout(900);
    }
    CaptureInfo local;
    CaptureInfo& info = diagnostics ? *diagnostics : local;
    auto result = inspect(automation.Get(), source, info);
    if (GetForegroundWindow() != source) return {{Issue::Switched}};
    // Hotkey-triggered hover fallback: only when there is no usable selection, read the word
    // under the mouse pointer with its surrounding sentence context. Never runs on its own.
    if (hoverFallback &&
        (result.selection.issue == Issue::Empty || result.selection.issue == Issue::Unsupported)) {
        POINT point = at ? *at : POINT{};
        if (at || GetCursorPos(&point)) {
            CaptureInfo hoverInfo;
            auto hover = captureHoverAt(source, point, &hoverInfo, recentOcr);
            if (hover.selection.issue == Issue::Ok ||
                hover.selection.issue == Issue::Protected ||
                hover.selection.issue == Issue::UntrustedDocument ||
                hover.selection.issue == Issue::Switched) {
                info = hoverInfo;
                return hover;
            }
            if (result.selection.issue == Issue::Unsupported &&
                hover.selection.issue != Issue::Unsupported) {
                info = hoverInfo;
                return hover;
            }
        }
    }
    return result;
}
} // namespace

Capture capture(HWND source, CaptureInfo* diagnostics, const POINT* at, bool recentOcr) {
    return captureWith(source, diagnostics, true, at, recentOcr);
}

Capture captureSelection(HWND source, CaptureInfo* diagnostics) {
    return captureWith(source, diagnostics, false);
}
std::optional<Span> hoverWordAt(View text, size_t offset) {
    auto wordChar = [](wchar_t c) {
        return (c >= L'A' && c <= L'Z') || (c >= L'a' && c <= L'z') ||
               (c >= L'0' && c <= L'9') || (c >= 0x80 && iswalpha(c));
    };
    auto connector = [](wchar_t c) {
        return c == L'\'' || c == L'\u2019' || c == L'-' || c == L'\u2010' || c == L'\u2011';
    };
    auto wordAt = [&](size_t i) { return i < text.size() && wordChar(text[i]); };
    size_t at = offset;
    if (!wordAt(at)) {
        if (offset > 0 && wordAt(offset - 1)) at = offset - 1;
        else return std::nullopt;
    }
    size_t a = at, b = at + 1;
    while (a > 0) {
        if (wordChar(text[a - 1])) --a;
        else if (connector(text[a - 1]) && a >= 2 && wordAt(a - 2)) --a;
        else break;
    }
    while (b < text.size()) {
        if (wordChar(text[b])) ++b;
        else if (connector(text[b]) && b + 1 < text.size() && wordAt(b + 1)) ++b;
        else break;
    }
    return Span{a, b};
}

Selection hoverLocate(View context, size_t offset, bool leftClipped, bool rightClipped,
                      bool surround) {
    auto word = hoverWordAt(context, offset);
    if (!word) return {Issue::Empty};
    return locate(context.substr(word->start, word->end - word->start), context, *word,
                  leftClipped, rightClipped, surround);
}
} // namespace reader
