// p5_drop.cpp - OLE 拖放目标：hover 高亮、Unicode 路径、多文件取首个。
#include "core.h"
#include "ui_layout.h"
#include "ui_input.h"
#include "ui_commands.h"
#include <oleidl.h>
#include <shlobj.h>
#include <shellapi.h>

#pragma comment(lib, "ole32.lib")

class CursorDropTarget : public IDropTarget
{
public:
	LONG refs = 1;

	STDMETHODIMP QueryInterface(REFIID iid, void** out) override
	{
		if (!out) return E_POINTER;
		if (iid == IID_IUnknown || iid == IID_IDropTarget)
		{
			*out = static_cast<IDropTarget*>(this);
			AddRef();
			return S_OK;
		}
		*out = nullptr;
		return E_NOINTERFACE;
	}

	STDMETHODIMP_(ULONG) AddRef() override { return (ULONG)InterlockedIncrement(&refs); }

	STDMETHODIMP_(ULONG) Release() override
	{
		LONG value = InterlockedDecrement(&refs);
		if (value == 0) delete this;
		return (ULONG)value;
	}

	STDMETHODIMP DragEnter(IDataObject* data, DWORD, POINTL, DWORD* effect) override
	{
		g.dropHover = HasFiles(data);
		if (effect) *effect = g.dropHover ? DROPEFFECT_COPY : DROPEFFECT_NONE;
		Invalid(PreviewRect());
		return S_OK;
	}

	STDMETHODIMP DragOver(DWORD, POINTL, DWORD* effect) override
	{
		if (effect) *effect = g.dropHover ? DROPEFFECT_COPY : DROPEFFECT_NONE;
		return S_OK;
	}

	STDMETHODIMP DragLeave() override
	{
		if (g.dropHover)
		{
			g.dropHover = false;
			Invalid(PreviewRect());
		}
		return S_OK;
	}

	STDMETHODIMP Drop(IDataObject* data, DWORD, POINTL, DWORD* effect) override
	{
		g.dropHover = false;
		if (effect) *effect = DROPEFFECT_COPY;
		std::wstring path = FirstPath(data);
		Invalid(PreviewRect());
		if (!path.empty())
		{
			CommitEdit();   // 数值框正编辑着时拖进来，先把编辑收掉
			HandleDroppedFile(path);
		}
		else SetStatus(L"拖入的内容不是文件", true);
		return S_OK;
	}

private:
	static bool HasFiles(IDataObject* data)
	{
		if (!data) return false;
		FORMATETC format = { CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL };
		return data->QueryGetData(&format) == S_OK;
	}

	static std::wstring FirstPath(IDataObject* data)
	{
		if (!data) return std::wstring();
		FORMATETC format = { CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL };
		STGMEDIUM medium = {};
		if (FAILED(data->GetData(&format, &medium))) return std::wstring();

		std::wstring path;
		HDROP drop = (HDROP)GlobalLock(medium.hGlobal);
		if (drop)
		{
			wchar_t buffer[MAX_PATH * 2] = {};
			if (DragQueryFileW(drop, 0, buffer, MAX_PATH * 2) > 0) path = buffer;
			GlobalUnlock(medium.hGlobal);
		}
		ReleaseStgMedium(&medium);
		return path;
	}
};

static CursorDropTarget* s_target = nullptr;

bool RegisterDropTarget(HWND hwnd)
{
	if (s_target) return true;
	s_target = new CursorDropTarget();
	if (FAILED(RegisterDragDrop(hwnd, s_target)))
	{
		s_target->Release();
		s_target = nullptr;
		return false;
	}
	return true;
}

void RevokeDropTarget()
{
	if (!s_target) return;
	if (g.hwnd) RevokeDragDrop(g.hwnd);
	s_target->Release();
	s_target = nullptr;
}
