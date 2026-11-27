#include "pch.h"
#include "NotificationMover.h"
#include "Utils.h"

namespace
{
	constexpr auto TOAST_WINDOW_CLASS = L"Windows.UI.Core.CoreWindow";

	//Untested outside EN_* Windows locale
	constexpr auto TOAST_WINDOW_TITLE = L"New Notification";
}

NotificationMover* NotificationMover::instance = nullptr;

NotificationMover::~NotificationMover()
{
	SetEnabled(false);
}

void NotificationMover::SetEnabled(bool value)
{
	if (enabled == value)
		return;

	enabled = value;

	if (enabled)
	{
		instance = this;

		showHook = SetWinEventHook(EVENT_OBJECT_SHOW, EVENT_OBJECT_SHOW,
			nullptr, OnWinEvent, 0, 0,
			WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);

		Refresh();
	}
	else
	{
		Unhook();

		if (instance == this)
			instance = nullptr;
	}
}

void NotificationMover::Refresh()
{
	if (!enabled)
		return;

	const auto hwnd = FindWindowEx(nullptr, nullptr, TOAST_WINDOW_CLASS, TOAST_WINDOW_TITLE);
	if (!hwnd)
		return;

	DWORD process_id = 0;
	GetWindowThreadProcessId(hwnd, &process_id);

	TrackProcess(process_id);
	Reposition(hwnd, false);
}

void NotificationMover::TrackProcess(DWORD processId)
{
	if (processId == 0 || (toastHook != nullptr && processId == toastProcessId))
		return;

	if (toastHook != nullptr)
		UnhookWinEvent(toastHook);

	//EVENT_OBJECT_SHOW .. EVENT_OBJECT_UNCLOAKED covers show, location change and uncloak.
	//Being limited to one process, the events in between cost next to nothing.
	toastHook = SetWinEventHook(EVENT_OBJECT_SHOW, EVENT_OBJECT_UNCLOAKED,
		nullptr, OnWinEvent, processId, 0,
		WINEVENT_OUTOFCONTEXT);

	toastProcessId = toastHook != nullptr ? processId : 0;
}

void NotificationMover::Unhook()
{
	if (showHook != nullptr)
	{
		UnhookWinEvent(showHook);
		showHook = nullptr;
	}

	if (toastHook != nullptr)
	{
		UnhookWinEvent(toastHook);
		toastHook = nullptr;
	}

	toastProcessId = 0;
}

void CALLBACK NotificationMover::OnWinEvent(HWINEVENTHOOK, DWORD event, HWND hwnd, LONG idObject, LONG idChild, DWORD, DWORD)
{
	const auto self = instance;

	if (self == nullptr || !self->enabled)
		return;

	if (hwnd == nullptr || idObject != OBJID_WINDOW || idChild != CHILDID_SELF)
		return;

	if (event != EVENT_OBJECT_SHOW && event != EVENT_OBJECT_UNCLOAKED && event != EVENT_OBJECT_LOCATIONCHANGE)
		return;

	if (!IsToastWindow(hwnd))
		return;

	if (event != EVENT_OBJECT_LOCATIONCHANGE)
	{
		DWORD process_id = 0;
		GetWindowThreadProcessId(hwnd, &process_id);
		self->TrackProcess(process_id);
	}

	//A location change is very often the echo of our own SetWindowPos: only act on
	//it when the window really is somewhere else.
	Reposition(hwnd, event != EVENT_OBJECT_LOCATIONCHANGE);
}

bool NotificationMover::IsToastWindow(HWND hwnd)
{
	wchar_t buffer[64] = {};

	if (GetClassName(hwnd, buffer, ARRAYSIZE(buffer)) == 0 || wcscmp(buffer, TOAST_WINDOW_CLASS) != 0)
		return false;

	//FindWindow, which is what was used to find this window before, ignores the case too
	if (GetWindowText(hwnd, buffer, ARRAYSIZE(buffer)) == 0 || _wcsicmp(buffer, TOAST_WINDOW_TITLE) != 0)
		return false;

	return true;
}

void NotificationMover::Reposition(HWND hwnd, bool force)
{
	double mon_dpi;
	int mon_height;
	int mon_width;
	Utils::GetMonitorSizeAndDpiFromWindow(hwnd, &mon_dpi, &mon_height, &mon_width);

	RECT rect = {};
	if (!GetWindowRect(hwnd, &rect))
		return;

	const int notification_width = rect.right - rect.left;

	const int x = static_cast<int>((double(mon_width) - notification_width) / 2.0);
	const int y = static_cast<int>(-70 * mon_dpi + 24.0 * mon_dpi);

	if (!force && rect.left == x && rect.top == y)
		return;

	SetWindowPos(hwnd, nullptr, x, y, 0, 0, SWP_NOSIZE);
}
