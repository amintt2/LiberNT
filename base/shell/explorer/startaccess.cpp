/*
 * PROJECT:     LiberNT Explorer
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     The accessible object of the Start panel, with one child for each item and one for the search field
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "precomp.h"
#include <oleacc.h>
#include "startpanel.h"

class CStartAccessible : public IAccessible
{
public:
    CStartAccessible(HWND hwnd, IAccessible *pStandard) : m_References(1), m_hwnd(hwnd), m_Standard(pStandard) {}
    virtual ~CStartAccessible() {}

    STDMETHODIMP QueryInterface(REFIID riid, void **ppv) override
    {
        if (!ppv)
            return E_POINTER;
        if (!IsEqualIID(riid, IID_IUnknown) && !IsEqualIID(riid, IID_IDispatch) && !IsEqualIID(riid, IID_IAccessible))
        {
            *ppv = NULL;
            return E_NOINTERFACE;
        }
        *ppv = static_cast<IAccessible *>(this);
        AddRef();
        return S_OK;
    }

    STDMETHODIMP_(ULONG) AddRef() override
    {
        return InterlockedIncrement(&m_References);
    }

    STDMETHODIMP_(ULONG) Release() override
    {
        LONG References = InterlockedDecrement(&m_References);

        if (!References)
            delete this;
        return References;
    }

    STDMETHODIMP GetTypeInfoCount(UINT *pctinfo) override
    {
        return m_Standard->GetTypeInfoCount(pctinfo);
    }

    STDMETHODIMP GetTypeInfo(UINT iTInfo, LCID lcid, ITypeInfo **ppTInfo) override
    {
        return m_Standard->GetTypeInfo(iTInfo, lcid, ppTInfo);
    }

    STDMETHODIMP GetIDsOfNames(REFIID riid, LPOLESTR *rgszNames, UINT cNames, LCID lcid, DISPID *rgDispId) override
    {
        return m_Standard->GetIDsOfNames(riid, rgszNames, cNames, lcid, rgDispId);
    }

    STDMETHODIMP Invoke(DISPID dispIdMember, REFIID riid, LCID lcid, WORD wFlags, DISPPARAMS *pDispParams, VARIANT *pVarResult,
                        EXCEPINFO *pExcepInfo, UINT *puArgErr) override
    {
        CComPtr<ITypeInfo> TypeInfo;
        HRESULT hr;

        if (!IsEqualIID(riid, IID_NULL))
            return DISP_E_UNKNOWNINTERFACE;
        hr = GetTypeInfo(0, lcid, &TypeInfo);
        return FAILED(hr) ? hr
                          : DispInvoke(static_cast<IAccessible *>(this), TypeInfo, dispIdMember, wFlags, pDispParams, pVarResult,
                                       pExcepInfo, puArgErr);
    }

    STDMETHODIMP get_accParent(IDispatch **ppdispParent) override
    {
        return m_Standard->get_accParent(ppdispParent);
    }

    STDMETHODIMP get_accChildCount(LONG *pcountChildren) override
    {
        CStartPanelView *pView = StartPanel_View(m_hwnd);

        if (!pcountChildren)
            return E_INVALIDARG;
        *pcountChildren = pView ? pView->ViewCount() + 1 : 0;
        return pView ? S_OK : CO_E_OBJNOTCONNECTED;
    }

    STDMETHODIMP get_accChild(VARIANT varChild, IDispatch **ppdispChild) override
    {
        CStartPanelView *pView;
        LONG Child;
        HRESULT hr;

        if (!ppdispChild)
            return E_INVALIDARG;
        *ppdispChild = NULL;
        hr = Find(varChild, &pView, &Child);
        if (FAILED(hr))
            return hr;
        if (Child == SearchChild(pView))
            return AccessibleObjectFromWindow(pView->ViewSearch(), OBJID_WINDOW, IID_IDispatch, (void **)ppdispChild);
        return S_FALSE;
    }

    STDMETHODIMP get_accName(VARIANT varChild, BSTR *pszName) override
    {
        CStartPanelView *pView;
        LONG Child;
        HRESULT hr = Text(varChild, pszName, &pView, &Child);

        if (hr != S_OK)
            return hr;
        return ReturnString(Child == CHILDID_SELF         ? CStringW((LPCWSTR)SM2Str(pView->ViewTitle()))
                            : Child == SearchChild(pView) ? CStringW((LPCWSTR)SM2Str(pView->ViewPrompt()))
                                                          : pView->ViewName(Child - 1),
                            pszName);
    }

    STDMETHODIMP get_accValue(VARIANT varChild, BSTR *pszValue) override
    {
        CStartPanelView *pView;
        LONG Child;
        HRESULT hr = Text(varChild, pszValue, &pView, &Child);

        return hr == S_OK ? DISP_E_MEMBERNOTFOUND : hr;
    }

    STDMETHODIMP get_accDescription(VARIANT varChild, BSTR *pszDescription) override
    {
        CStartPanelView *pView;
        LONG Child;
        HRESULT hr = Text(varChild, pszDescription, &pView, &Child);

        if (hr != S_OK)
            return hr;
        return ReturnString(Child == CHILDID_SELF || Child == SearchChild(pView) ? CStringW() : pView->ViewDetail(Child - 1), pszDescription);
    }

    STDMETHODIMP get_accRole(VARIANT varChild, VARIANT *pvarRole) override
    {
        CStartPanelView *pView;
        LONG Child;
        HRESULT hr;

        if (!pvarRole)
            return E_INVALIDARG;
        V_VT(pvarRole) = VT_EMPTY;
        hr = Find(varChild, &pView, &Child);
        if (FAILED(hr))
            return hr;
        V_VT(pvarRole) = VT_I4;
        V_I4(pvarRole) = Child == CHILDID_SELF         ? ROLE_SYSTEM_PANE
                         : Child == SearchChild(pView) ? ROLE_SYSTEM_TEXT
                                                       : ItemRole(pView->ViewItem(Child - 1)->Kind);
        return S_OK;
    }

    STDMETHODIMP get_accState(VARIANT varChild, VARIANT *pvarState) override
    {
        CStartPanelView *pView;
        const START_ITEM *pItem;
        LONG Child, State = 0;
        RECT rc;
        HRESULT hr;

        if (!pvarState)
            return E_INVALIDARG;
        V_VT(pvarState) = VT_EMPTY;
        hr = Find(varChild, &pView, &Child);
        if (FAILED(hr))
            return hr;
        if (Child == CHILDID_SELF)
            return m_Standard->get_accState(varChild, pvarState);
        if (Child == SearchChild(pView))
        {
            State = STATE_SYSTEM_FOCUSABLE | (GetFocus() == pView->ViewSearch() ? STATE_SYSTEM_FOCUSED : 0);
        }
        else
        {
            pItem = pView->ViewItem(Child - 1);
            if (pItem->Kind == StartKindHeading)
                State = STATE_SYSTEM_READONLY;
            else if (pItem->Disabled)
                State = STATE_SYSTEM_UNAVAILABLE;
            else
                State = STATE_SYSTEM_FOCUSABLE;
            if (pView->ViewFocus() == Child - 1)
                State |= STATE_SYSTEM_FOCUSED;
            if (pItem->Kind == StartKindResult)
                State |= STATE_SYSTEM_SELECTABLE | (pView->ViewSelection() == Child - 1 ? STATE_SYSTEM_SELECTED : 0);
            if (pItem->Kind == StartKindUser || pItem->Kind == StartKindPower)
                State |= STATE_SYSTEM_HASPOPUP;
            if (!pView->ViewRect(Child - 1, &rc))
                State |= STATE_SYSTEM_OFFSCREEN;
        }
        V_VT(pvarState) = VT_I4;
        V_I4(pvarState) = State;
        return S_OK;
    }

    STDMETHODIMP get_accHelp(VARIANT varChild, BSTR *pszHelp) override
    {
        return get_accValue(varChild, pszHelp);
    }

    STDMETHODIMP get_accHelpTopic(BSTR *pszHelpFile, VARIANT varChild, LONG *pidTopic) override
    {
        if (!pszHelpFile || !pidTopic)
            return E_INVALIDARG;
        *pszHelpFile = NULL;
        *pidTopic = 0;
        return DISP_E_MEMBERNOTFOUND;
    }

    STDMETHODIMP get_accKeyboardShortcut(VARIANT varChild, BSTR *pszKeyboardShortcut) override
    {
        return get_accValue(varChild, pszKeyboardShortcut);
    }

    STDMETHODIMP get_accFocus(VARIANT *pvarChild) override
    {
        CStartPanelView *pView = StartPanel_View(m_hwnd);

        if (!pvarChild)
            return E_INVALIDARG;
        V_VT(pvarChild) = VT_EMPTY;
        if (!pView)
            return CO_E_OBJNOTCONNECTED;
        if (GetFocus() == pView->ViewSearch())
        {
            V_VT(pvarChild) = VT_DISPATCH;
            return AccessibleObjectFromWindow(pView->ViewSearch(), OBJID_CLIENT, IID_IDispatch, (void **)&V_DISPATCH(pvarChild));
        }
        if (GetFocus() != m_hwnd)
            return S_FALSE;
        V_VT(pvarChild) = VT_I4;
        V_I4(pvarChild) = pView->ViewFocus() + 1;
        return S_OK;
    }

    STDMETHODIMP get_accSelection(VARIANT *pvarChildren) override
    {
        CStartPanelView *pView = StartPanel_View(m_hwnd);

        if (!pvarChildren)
            return E_INVALIDARG;
        V_VT(pvarChildren) = VT_EMPTY;
        if (!pView)
            return CO_E_OBJNOTCONNECTED;
        if (pView->ViewSelection() == START_NO_ITEM)
            return S_FALSE;
        V_VT(pvarChildren) = VT_I4;
        V_I4(pvarChildren) = pView->ViewSelection() + 1;
        return S_OK;
    }

    STDMETHODIMP get_accDefaultAction(VARIANT varChild, BSTR *pszDefaultAction) override
    {
        CStartPanelView *pView;
        LONG Child;
        HRESULT hr = Text(varChild, pszDefaultAction, &pView, &Child);

        if (hr != S_OK)
            return hr;
        if (Child == CHILDID_SELF || Child == SearchChild(pView) || !StartCanFocus(pView->ViewItem(Child - 1)))
            return DISP_E_MEMBERNOTFOUND;
        return ReturnString(CStringW((LPCWSTR)SM2Str(IDS_SP_OPEN)), pszDefaultAction);
    }

    STDMETHODIMP accSelect(LONG flagsSelect, VARIANT varChild) override
    {
        UNREFERENCED_PARAMETER(flagsSelect);
        UNREFERENCED_PARAMETER(varChild);
        return DISP_E_MEMBERNOTFOUND;
    }

    STDMETHODIMP accLocation(LONG *pxLeft, LONG *pyTop, LONG *pcxWidth, LONG *pcyHeight, VARIANT varChild) override
    {
        CStartPanelView *pView;
        LONG Child;
        RECT rc;
        HRESULT hr;

        if (!pxLeft || !pyTop || !pcxWidth || !pcyHeight)
            return E_INVALIDARG;
        *pxLeft = *pyTop = *pcxWidth = *pcyHeight = 0;
        hr = Find(varChild, &pView, &Child);
        if (FAILED(hr))
            return hr;
        if (Child == CHILDID_SELF)
            GetWindowRect(m_hwnd, &rc);
        else if (Child == SearchChild(pView))
            GetWindowRect(pView->ViewSearch(), &rc);
        else
            pView->ViewRect(Child - 1, &rc);
        *pxLeft = rc.left;
        *pyTop = rc.top;
        *pcxWidth = rc.right - rc.left;
        *pcyHeight = rc.bottom - rc.top;
        return S_OK;
    }

    STDMETHODIMP accNavigate(LONG navDir, VARIANT varStart, VARIANT *pvarEndUpAt) override
    {
        CStartPanelView *pView;
        LONG Child;
        HRESULT hr;

        if (!pvarEndUpAt)
            return E_INVALIDARG;
        V_VT(pvarEndUpAt) = VT_EMPTY;
        hr = Find(varStart, &pView, &Child);
        if (FAILED(hr))
            return hr;
        if (Child == CHILDID_SELF && navDir != NAVDIR_FIRSTCHILD && navDir != NAVDIR_LASTCHILD)
            return m_Standard->accNavigate(navDir, varStart, pvarEndUpAt);
        switch (navDir)
        {
            case NAVDIR_FIRSTCHILD:
                Child = Child == CHILDID_SELF ? 1 : 0;
                break;
            case NAVDIR_LASTCHILD:
                Child = Child == CHILDID_SELF ? SearchChild(pView) : 0;
                break;
            case NAVDIR_NEXT:
            case NAVDIR_PREVIOUS:
                Child += navDir == NAVDIR_NEXT ? 1 : -1;
                break;
            default:
                return DISP_E_MEMBERNOTFOUND;
        }
        if (Child < 1 || Child > SearchChild(pView))
            return S_FALSE;
        V_VT(pvarEndUpAt) = VT_I4;
        V_I4(pvarEndUpAt) = Child;
        return S_OK;
    }

    STDMETHODIMP accHitTest(LONG xLeft, LONG yTop, VARIANT *pvarChild) override
    {
        CStartPanelView *pView = StartPanel_View(m_hwnd);
        POINT pt = { xLeft, yTop };
        RECT rc;

        if (!pvarChild)
            return E_INVALIDARG;
        V_VT(pvarChild) = VT_EMPTY;
        if (!pView)
            return CO_E_OBJNOTCONNECTED;
        if (!GetWindowRect(m_hwnd, &rc) || !PtInRect(&rc, pt))
            return S_FALSE;
        V_VT(pvarChild) = VT_I4;
        V_I4(pvarChild) = GetWindowRect(pView->ViewSearch(), &rc) && PtInRect(&rc, pt) ? SearchChild(pView) : pView->ViewHit(pt) + 1;
        return S_OK;
    }

    STDMETHODIMP accDoDefaultAction(VARIANT varChild) override
    {
        CStartPanelView *pView;
        LONG Child;
        HRESULT hr = Find(varChild, &pView, &Child);

        if (FAILED(hr))
            return hr;
        if (Child == CHILDID_SELF || Child == SearchChild(pView) || !StartCanFocus(pView->ViewItem(Child - 1)))
            return DISP_E_MEMBERNOTFOUND;
        pView->ViewInvoke(Child - 1);
        return S_OK;
    }

    STDMETHODIMP put_accName(VARIANT varChild, BSTR szName) override
    {
        UNREFERENCED_PARAMETER(varChild);
        UNREFERENCED_PARAMETER(szName);
        return DISP_E_MEMBERNOTFOUND;
    }

    STDMETHODIMP put_accValue(VARIANT varChild, BSTR szValue) override
    {
        UNREFERENCED_PARAMETER(varChild);
        UNREFERENCED_PARAMETER(szValue);
        return DISP_E_MEMBERNOTFOUND;
    }

private:
    static LONG SearchChild(CStartPanelView *pView)
    {
        return pView->ViewCount() + 1;
    }

    static LONG ItemRole(START_KIND Kind)
    {
        switch (Kind)
        {
            case StartKindHeading:
                return ROLE_SYSTEM_STATICTEXT;
            case StartKindPin:
            case StartKindRecent:
            case StartKindApp:
            case StartKindResult:
                return ROLE_SYSTEM_LISTITEM;
            default:
                return ROLE_SYSTEM_PUSHBUTTON;
        }
    }

    HRESULT Find(const VARIANT &varChild, CStartPanelView **ppView, LONG *pChild)
    {
        *ppView = StartPanel_View(m_hwnd);
        if (!*ppView)
            return CO_E_OBJNOTCONNECTED;
        if (V_VT(&varChild) != VT_I4 || V_I4(&varChild) < 0 || V_I4(&varChild) > SearchChild(*ppView))
            return E_INVALIDARG;
        *pChild = V_I4(&varChild);
        return S_OK;
    }

    HRESULT Text(const VARIANT &varChild, BSTR *pszText, CStartPanelView **ppView, LONG *pChild)
    {
        if (!pszText)
            return E_INVALIDARG;
        *pszText = NULL;
        return Find(varChild, ppView, pChild);
    }

    static HRESULT ReturnString(const CStringW &Text, BSTR *pszText)
    {
        if (Text.IsEmpty())
            return S_FALSE;
        *pszText = SysAllocString(Text);
        return *pszText ? S_OK : E_OUTOFMEMORY;
    }

    LONG m_References;
    HWND m_hwnd;
    CComPtr<IAccessible> m_Standard;
};

LRESULT
StartPanel_Accessible(HWND hwnd, WPARAM wParam)
{
    CComPtr<IAccessible> Standard;
    CStartAccessible *pAccessible;
    LRESULT Result;

    if (FAILED(CreateStdAccessibleObject(hwnd, OBJID_CLIENT, IID_IAccessible, (void **)&Standard)))
        return 0;
    pAccessible = new CStartAccessible(hwnd, Standard);
    if (!pAccessible)
        return 0;
    Result = LresultFromObject(IID_IAccessible, wParam, static_cast<IAccessible *>(pAccessible));
    pAccessible->Release();
    return Result;
}
