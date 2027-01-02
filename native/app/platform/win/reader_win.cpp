#include "platform/win/reader_win.h"

#include <objbase.h>
#include <oleauto.h>
#include <uiautomation.h>

#include <atomic>
#include <cmath>
#include <cstdio>
#include <new>

#ifdef small  // rpcndr.h
#undef small
#endif
#include "core/ui/reader.h"

#pragma comment(lib, "uiautomationcore.lib")
#pragma comment(lib, "oleaut32.lib")

namespace fn::win {
using ui::Reader;
using ui::ReaderNode;
using ui::Role;

namespace {
HWND gWin = nullptr;
Reader* gReader = nullptr;  // null once the window closes: an element somebody still holds says "not there"
std::function<float()> gScale;

std::wstring wide(const std::string& s) {
  if (s.empty()) return {};
  std::wstring w((size_t)MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0), 0);
  MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), (int)w.size());
  return w;
}
BSTR bstr(const std::string& s) { const std::wstring w = wide(s); return SysAllocStringLen(w.data(), (UINT)w.size()); }

// One element: the window itself (id 0) or a control. It keeps nothing but the number: every answer is looked up.
// UseComThreading: Windows brings every call to the thread that made it, the UI thread.
class Element final : public IRawElementProviderSimple, public IRawElementProviderFragment, public IRawElementProviderFragmentRoot,
                      public IInvokeProvider, public IToggleProvider, public IValueProvider, public ISelectionItemProvider {
 public:
  explicit Element(int id) : fId(id) {}
  virtual ~Element() = default;

  // ---- IUnknown
  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override {
    if (!out) return E_POINTER;
    *out = nullptr;
    if (iid == __uuidof(IUnknown) || iid == __uuidof(IRawElementProviderSimple)) *out = static_cast<IRawElementProviderSimple*>(this);
    else if (iid == __uuidof(IRawElementProviderFragment)) *out = static_cast<IRawElementProviderFragment*>(this);
    else if (iid == __uuidof(IRawElementProviderFragmentRoot) && !fId) *out = static_cast<IRawElementProviderFragmentRoot*>(this);
    else if (iid == __uuidof(IInvokeProvider)) *out = static_cast<IInvokeProvider*>(this);
    else if (iid == __uuidof(IToggleProvider)) *out = static_cast<IToggleProvider*>(this);
    else if (iid == __uuidof(IValueProvider)) *out = static_cast<IValueProvider*>(this);
    else if (iid == __uuidof(ISelectionItemProvider)) *out = static_cast<ISelectionItemProvider*>(this);
    if (!*out) return E_NOINTERFACE;
    AddRef();
    return S_OK;
  }
  ULONG STDMETHODCALLTYPE AddRef() override { return ++fRefs; }
  ULONG STDMETHODCALLTYPE Release() override {
    const ULONG n = --fRefs;
    if (!n) delete this;
    return n;
  }

  // ---- IRawElementProviderSimple
  HRESULT STDMETHODCALLTYPE get_ProviderOptions(ProviderOptions* o) override {
    *o = (ProviderOptions)(ProviderOptions_ServerSideProvider | ProviderOptions_UseComThreading);
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE GetPatternProvider(PATTERNID p, IUnknown** out) override {
    *out = nullptr;
    if (!fId) return S_OK;
    const ReaderNode* n = node();
    if (!n) return UIA_E_ELEMENTNOTAVAILABLE;
    if ((p == UIA_InvokePatternId && n->presses && n->on < 0) || (p == UIA_TogglePatternId && n->on >= 0 && n->presses) ||
        (p == UIA_ValuePatternId && (n->role == Role::Slider || n->role == Role::Field || !n->value.empty())) ||
        (p == UIA_SelectionItemPatternId && n->role == Role::Row)) {
      *out = static_cast<IRawElementProviderSimple*>(this);
      AddRef();
    }
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE GetPropertyValue(PROPERTYID p, VARIANT* v) override {
    VariantInit(v);
    auto text = [&](const std::string& s) { if (!s.empty()) { v->vt = VT_BSTR; v->bstrVal = bstr(s); } return S_OK; };
    auto flag = [&](bool b) { v->vt = VT_BOOL; v->boolVal = b ? VARIANT_TRUE : VARIANT_FALSE; return S_OK; };
    if (!fId) {
      if (p == UIA_NamePropertyId) return text("Fortuan");
      if (p == UIA_ControlTypePropertyId) { v->vt = VT_I4; v->lVal = UIA_WindowControlTypeId; }
      return S_OK;
    }
    const ReaderNode* n = node();
    if (!n) return UIA_E_ELEMENTNOTAVAILABLE;
    const bool rests = n->role == Role::Group || n->role == Role::Window || n->role == Role::Menu || n->role == Role::Text;
    switch (p) {
      case UIA_NamePropertyId: return text(n->name);
      case UIA_HelpTextPropertyId: return text(n->help);
      case UIA_AutomationIdPropertyId: return text(std::to_string(n->id));
      case UIA_ItemStatusPropertyId: return n->role == Role::Row ? text(n->value) : S_OK;
      case UIA_ControlTypePropertyId: v->vt = VT_I4; v->lVal = type(*n); return S_OK;
      case UIA_IsEnabledPropertyId: return flag(n->enabled);
      case UIA_IsKeyboardFocusablePropertyId: return flag(n->focusable || n->role == Role::MenuItem);
      case UIA_HasKeyboardFocusPropertyId: return flag(gReader->focus() == fId && ::GetFocus() == gWin);
      case UIA_IsControlElementPropertyId: return flag(true);
      case UIA_IsContentElementPropertyId: return flag(!rests || n->role == Role::Text);
      case UIA_IsOffscreenPropertyId: {
        RECT c;
        GetClientRect(gWin, &c);
        const float k = gScale();
        return flag(n->rect.right() <= 0 || n->rect.bottom() <= 0 || n->rect.left() * k >= c.right || n->rect.top() * k >= c.bottom);
      }
      default: return S_OK;
    }
  }
  HRESULT STDMETHODCALLTYPE get_HostRawElementProvider(IRawElementProviderSimple** out) override {
    *out = nullptr;
    return fId ? S_OK : gReader ? UiaHostProviderFromHwnd(gWin, out) : UIA_E_ELEMENTNOTAVAILABLE;
  }

  // ---- IRawElementProviderFragment
  HRESULT STDMETHODCALLTYPE Navigate(NavigateDirection d, IRawElementProviderFragment** out) override {
    *out = nullptr;
    if (!gReader) return UIA_E_ELEMENTNOTAVAILABLE;
    const ReaderNode* n = fId ? node() : nullptr;
    if (fId && !n) return UIA_E_ELEMENTNOTAVAILABLE;
    const std::vector<int>& kids = fId ? n->kids : gReader->top();
    int to = -1;  // none
    if (d == NavigateDirection_FirstChild) { if (!kids.empty()) to = kids.front(); }
    else if (d == NavigateDirection_LastChild) { if (!kids.empty()) to = kids.back(); }
    else if (fId && d == NavigateDirection_Parent) to = n->parent;
    else if (fId) {
      const ReaderNode* up = n->parent ? gReader->node(n->parent) : nullptr;
      const std::vector<int>& row = up ? up->kids : gReader->top();
      for (size_t i = 0; i < row.size(); ++i) {
        if (row[i] != fId) continue;
        if (d == NavigateDirection_NextSibling && i + 1 < row.size()) to = row[i + 1];
        if (d == NavigateDirection_PreviousSibling && i) to = row[i - 1];
        break;
      }
    }
    if (to >= 0) *out = new (std::nothrow) Element(to);
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE GetRuntimeId(SAFEARRAY** out) override {
    *out = nullptr;
    if (!fId) return S_OK;  // the window's own
    int id[2] = {UiaAppendRuntimeId, fId};
    SAFEARRAY* a = SafeArrayCreateVector(VT_I4, 0, 2);
    if (!a) return E_OUTOFMEMORY;
    for (LONG i = 0; i < 2; ++i) SafeArrayPutElement(a, &i, &id[i]);
    *out = a;
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE get_BoundingRectangle(UiaRect* r) override {
    *r = {0, 0, 0, 0};
    if (!fId) return S_OK;  // the window's own
    const ReaderNode* n = node();
    if (!n) return UIA_E_ELEMENTNOTAVAILABLE;
    const float k = gScale();
    POINT p{0, 0};
    ClientToScreen(gWin, &p);
    *r = {p.x + (double)n->rect.left() * k, p.y + (double)n->rect.top() * k, (double)n->rect.width() * k, (double)n->rect.height() * k};
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE GetEmbeddedFragmentRoots(SAFEARRAY** out) override { *out = nullptr; return S_OK; }
  HRESULT STDMETHODCALLTYPE SetFocus() override {
    if (!gReader) return UIA_E_ELEMENTNOTAVAILABLE;
    ::SetFocus(gWin);
    if (fId) gReader->focusOn(fId);
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE get_FragmentRoot(IRawElementProviderFragmentRoot** out) override {
    *out = gReader ? new (std::nothrow) Element(0) : nullptr;
    return gReader ? S_OK : UIA_E_ELEMENTNOTAVAILABLE;
  }

  // ---- IRawElementProviderFragmentRoot
  HRESULT STDMETHODCALLTYPE ElementProviderFromPoint(double x, double y, IRawElementProviderFragment** out) override {
    *out = nullptr;
    if (!gReader) return UIA_E_ELEMENTNOTAVAILABLE;
    POINT p{(LONG)std::lround(x), (LONG)std::lround(y)};
    ScreenToClient(gWin, &p);
    const float k = gScale();
    if (const int id = gReader->at({p.x / k, p.y / k})) *out = new (std::nothrow) Element(id);
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE GetFocus(IRawElementProviderFragment** out) override {
    *out = nullptr;
    if (!gReader) return UIA_E_ELEMENTNOTAVAILABLE;
    if (const int id = gReader->focus()) *out = new (std::nothrow) Element(id);
    return S_OK;
  }

  // ---- the patterns. A press can open a question that waits for its answer: it runs after the reader has its reply
  HRESULT STDMETHODCALLTYPE Invoke() override { return later(); }
  HRESULT STDMETHODCALLTYPE Toggle() override { return later(); }
  HRESULT STDMETHODCALLTYPE get_ToggleState(ToggleState* s) override {
    const ReaderNode* n = node();
    if (!n) return UIA_E_ELEMENTNOTAVAILABLE;
    *s = n->on > 0 ? ToggleState_On : ToggleState_Off;
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE SetValue(LPCWSTR) override { return UIA_E_INVALIDOPERATION; }
  HRESULT STDMETHODCALLTYPE get_Value(BSTR* v) override {
    const ReaderNode* n = node();
    if (!n) { *v = nullptr; return UIA_E_ELEMENTNOTAVAILABLE; }
    *v = bstr(n->value);
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE get_IsReadOnly(BOOL* b) override { *b = TRUE; return S_OK; }  // the arrow keys and typing change it
  HRESULT STDMETHODCALLTYPE Select() override { return later(); }
  HRESULT STDMETHODCALLTYPE AddToSelection() override { return UIA_E_INVALIDOPERATION; }
  HRESULT STDMETHODCALLTYPE RemoveFromSelection() override { return UIA_E_INVALIDOPERATION; }
  HRESULT STDMETHODCALLTYPE get_IsSelected(BOOL* b) override {
    const ReaderNode* n = node();
    *b = n && n->chosen;
    return n ? S_OK : UIA_E_ELEMENTNOTAVAILABLE;
  }
  HRESULT STDMETHODCALLTYPE get_SelectionContainer(IRawElementProviderSimple** out) override { *out = nullptr; return S_OK; }

 private:
  const ReaderNode* node() const { return gReader ? gReader->node(fId) : nullptr; }
  HRESULT later() {
    const ReaderNode* n = node();
    if (!n) return UIA_E_ELEMENTNOTAVAILABLE;
    if (!n->enabled) return UIA_E_ELEMENTNOTENABLED;
    PostMessageW(gWin, kReaderPress, (WPARAM)fId, 0);
    return S_OK;
  }
  static long type(const ReaderNode& n) {
    switch (n.role) {
      case Role::Group: return UIA_GroupControlTypeId;
      case Role::Window: return UIA_PaneControlTypeId;
      case Role::Menu: return UIA_MenuControlTypeId;
      case Role::MenuItem: return UIA_MenuItemControlTypeId;
      case Role::Switch: return UIA_CheckBoxControlTypeId;
      case Role::Slider: return UIA_SliderControlTypeId;
      case Role::Field: return UIA_EditControlTypeId;
      case Role::Row: return UIA_ListItemControlTypeId;
      case Role::Button: return UIA_ButtonControlTypeId;
      default: return UIA_TextControlTypeId;
    }
  }
  std::atomic<ULONG> fRefs{1};
  const int fId;
};

void raise(Reader::Told what, int id, const std::string& text) {
  if (!gReader) return;
  Element* e = new (std::nothrow) Element(what == Reader::Told::Focus || what == Reader::Told::Value ? id : 0);
  if (!e) return;
  switch (what) {
    case Reader::Told::Focus:
      if (::GetFocus() == gWin) UiaRaiseAutomationEvent(e, UIA_AutomationFocusChangedEventId);
      break;
    case Reader::Told::Value: {
      const ReaderNode* n = gReader->node(id);
      if (!n) break;
      VARIANT was, now;
      VariantInit(&was);
      VariantInit(&now);
      if (n->on >= 0) {
        now.vt = VT_I4;
        now.lVal = n->on ? ToggleState_On : ToggleState_Off;
        UiaRaiseAutomationPropertyChangedEvent(e, UIA_ToggleToggleStatePropertyId, was, now);
      } else {
        now.vt = VT_BSTR;
        now.bstrVal = bstr(n->value);
        UiaRaiseAutomationPropertyChangedEvent(e, UIA_ValueValuePropertyId, was, now);
      }
      VariantClear(&now);
      break;
    }
    case Reader::Told::Layout: {
      int id2[2] = {UiaAppendRuntimeId, 0};
      UiaRaiseStructureChangedEvent(e, StructureChangeType_ChildrenInvalidated, id2, 2);
      break;
    }
    case Reader::Told::Say: {  // Windows 10 1709 and later
      using Fn = HRESULT(WINAPI*)(IRawElementProviderSimple*, int, int, BSTR, BSTR);
      static const HMODULE dll = GetModuleHandleW(L"uiautomationcore.dll");
      static const Fn fn = dll ? reinterpret_cast<Fn>(reinterpret_cast<void*>(GetProcAddress(dll, "UiaRaiseNotificationEvent"))) : nullptr;
      if (!fn) break;
      BSTR say = bstr(text), of = SysAllocString(L"Fortuan");
      fn(e, 4 /*NotificationKind_Other*/, 3 /*NotificationProcessing_MostRecent*/, say, of);
      SysFreeString(say);
      SysFreeString(of);
      break;
    }
  }
  e->Release();
}

bool readerRuns() {
  BOOL on = FALSE;
  if (SystemParametersInfoW(SPI_GETSCREENREADER, 0, &on, 0) && on) return true;  // NVDA, JAWS
  DWORD run = 0, n = sizeof(run);  // Narrator does not set that flag
  return RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Narrator\\NoRoam", L"RunningState", RRF_RT_REG_DWORD, nullptr, &run, &n) == ERROR_SUCCESS && run;
}
}  // namespace

void readerLook(HWND h, Reader& r, std::function<float()> scale) {
  gWin = h;
  gReader = &r;
  gScale = std::move(scale);
  r.tell = raise;
  r.listening = readerRuns();
}

bool readerAsk(HWND h, Reader& r, std::function<float()> scale, WPARAM wp, LPARAM lp, LRESULT& out) {
  if ((LONG)lp != (LONG)UiaRootObjectId) return false;
  readerLook(h, r, std::move(scale));
  Element* e = new (std::nothrow) Element(0);
  if (!e) return false;
  out = UiaReturnRawElementProvider(h, wp, lp, e);
  e->Release();
  return true;
}

void readerGone(HWND h) {
  if (gReader) gReader->tell = nullptr;
  gReader = nullptr;
  UiaReturnRawElementProvider(h, 0, 0, nullptr);
}

std::string readerCheck(HWND h) {
  std::string out = "{\"error\":\"no UI Automation\"}";
  if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) return out;
  IUIAutomation* ui = nullptr;
  if (SUCCEEDED(CoCreateInstance(__uuidof(CUIAutomation), nullptr, CLSCTX_INPROC_SERVER, __uuidof(IUIAutomation), reinterpret_cast<void**>(&ui))) && ui) {
    IUIAutomationElement* win = nullptr;
    IUIAutomationCondition* any = nullptr;
    IUIAutomationElementArray* all = nullptr;
    int n = 0, named = 0, buttons = 0, bare = 0;
    std::string names;
    if (SUCCEEDED(ui->ElementFromHandle(h, &win)) && win && SUCCEEDED(ui->CreateTrueCondition(&any)) &&
        SUCCEEDED(win->FindAll(TreeScope_Descendants, any, &all)) && all) {
      all->get_Length(&n);
      for (int i = 0; i < n; ++i) {
        IUIAutomationElement* e = nullptr;
        if (FAILED(all->GetElement(i, &e)) || !e) continue;
        BSTR name = nullptr;
        CONTROLTYPEID type = 0;
        e->get_CurrentName(&name);
        e->get_CurrentControlType(&type);
        const bool has = name && SysStringLen(name);
        named += has;
        buttons += type == UIA_ButtonControlTypeId;
        bare += !has && (type == UIA_ButtonControlTypeId || type == UIA_CheckBoxControlTypeId || type == UIA_SliderControlTypeId);
        if (has && named <= 40) {
          char b[400];
          const int got = WideCharToMultiByte(CP_UTF8, 0, name, (int)SysStringLen(name), b, (int)sizeof b, nullptr, nullptr);
          std::string s(b, (size_t)std::max(0, got));
          for (char& c : s) if (c == '"' || c == '\\' || (unsigned char)c < 32) c = ' ';
          names += (names.empty() ? "\"" : ",\"") + s + "\"";
        }
        SysFreeString(name);
        e->Release();
      }
    }
    out = "{\"elements\":" + std::to_string(n) + ",\"named\":" + std::to_string(named) + ",\"buttons\":" + std::to_string(buttons) +
          ",\"withoutName\":" + std::to_string(bare) + ",\"names\":[" + names + "]}";
    if (all) all->Release();
    if (any) any->Release();
    if (win) win->Release();
    ui->Release();
  }
  CoUninitialize();
  return out;
}

}  // namespace fn::win
