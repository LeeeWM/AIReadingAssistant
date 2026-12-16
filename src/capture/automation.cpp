#include "capture/automation.h"
#include <objbase.h>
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
    if (!check || *check != context) return result;
    result.verifiedRange = true;
    result.before = before->text.size();
    result.after = after->text.size();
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

Capture inspect(IUIAutomation* automation, HWND source, CaptureInfo& info) {
    ComPtr<Element> focused;
    if (FAILED(automation->GetFocusedElement(&focused)) || !focused) return {{Issue::Unsupported}};
    if (GetForegroundWindow() != source) return {{Issue::Switched}};
    ComPtr<IUIAutomationTreeWalker> walker;
    if (FAILED(automation->get_RawViewWalker(&walker)) || !walker) return {{Issue::Unsupported}};

    ComPtr<IUIAutomationTextPattern> pattern;
    bool sameWindow = false, foundEdit = false;
    auto current = focused;
    for (int depth = 0; current && depth < 32; ++depth) {
        CONTROLTYPEID type{};
        UIA_HWND native{};
        if (FAILED(current->get_CurrentControlType(&type)) ||
            FAILED(current->get_CurrentNativeWindowHandle(&native))) return {{Issue::Unsupported}};
        auto window = reinterpret_cast<HWND>(native);
        if (depth == 0) info.focused = type;
        if (!belongs(window, source)) return {{Issue::Switched}};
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
    auto result = fromRange(range.Get(), foundEdit || info.enclosing == UIA_EditControlTypeId);

    ComPtr<Element> stillFocused;
    BOOL same{};
    if (FAILED(automation->GetFocusedElement(&stillFocused)) || !stillFocused ||
        FAILED(automation->CompareElements(focused.Get(), stillFocused.Get(), &same)) || !same)
        return {{Issue::Switched}};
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
            read(lastRange.Get(), int(maxSelectedBytes+1)) != result.selection.snapshot.selected)
            return {{Issue::Switched}};
    }
    return result;
}
} // namespace

bool unsafeDocument(const CaptureInfo& info) {
    // Edge's PDF page groups returned shifted words even when the UIA range round-tripped.
    return info.pdf || (info.focused == UIA_GroupControlTypeId && info.provider == UIA_DocumentControlTypeId);
}

Capture capture(HWND source, CaptureInfo* diagnostics) {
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
    auto result = inspect(automation.Get(), source, diagnostics ? *diagnostics : local);
    if (GetForegroundWindow() != source) return {{Issue::Switched}};
    return result;
}
} // namespace reader
