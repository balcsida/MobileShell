#include "pch.h"
#include "WifiSignalWatcher.h"

#pragma comment(lib, "wlanapi.lib")

namespace
{
	//What Windows reports about the network profile can be a moment behind the
	//WLAN service, so every change is looked at a second time a bit later.
	constexpr LONGLONG SECOND_LOOK_DELAY_MS = 2000;
}

WifiSignalWatcher::~WifiSignalWatcher()
{
	Stop();
}

void WifiSignalWatcher::Start(std::function<void()> onChanged)
{
	Stop();

	callback = std::move(onChanged);

	work = CreateThreadpoolWork(OnWork, this, nullptr);
	timer = CreateThreadpoolTimer(OnTimer, this, nullptr);

	{
		std::unique_lock lock(stateLock);
		running = true;
	}

	DWORD negotiated_version = 0;
	if (WlanOpenHandle(2, nullptr, &negotiated_version, &wlanClient) == ERROR_SUCCESS)
	{
		const auto result = WlanRegisterNotification(wlanClient,
			WLAN_NOTIFICATION_SOURCE_ACM | WLAN_NOTIFICATION_SOURCE_MSM,
			TRUE,
			OnWlanNotification,
			this,
			nullptr,
			nullptr);

		if (result != ERROR_SUCCESS)
		{
			WlanCloseHandle(wlanClient, nullptr);
			wlanClient = nullptr;
		}
	}
	else
	{
		//No WLAN service on this machine
		wlanClient = nullptr;
	}

	//Initial value
	RequestRefresh();
}

void WifiSignalWatcher::Stop()
{
	{
		//From here on RequestRefresh does nothing. Not held any longer than this:
		//the calls below wait for callbacks that may be inside RequestRefresh.
		std::unique_lock lock(stateLock);
		running = false;
	}

	if (wlanClient != nullptr)
	{
		WlanCloseHandle(wlanClient, nullptr);
		wlanClient = nullptr;
	}

	if (timer != nullptr)
	{
		SetThreadpoolTimer(timer, nullptr, 0, 0);
		WaitForThreadpoolTimerCallbacks(timer, TRUE);
		CloseThreadpoolTimer(timer);
		timer = nullptr;
	}

	if (work != nullptr)
	{
		WaitForThreadpoolWorkCallbacks(work, TRUE);
		CloseThreadpoolWork(work);
		work = nullptr;
	}

	callback = nullptr;
}

void WifiSignalWatcher::RequestRefresh()
{
	std::shared_lock lock(stateLock);

	if (!running)
		return;

	if (work != nullptr)
		SubmitThreadpoolWork(work);

	if (timer != nullptr)
	{
		//Relative due time, in 100ns units. Setting it again simply pushes it back.
		ULARGE_INTEGER due;
		due.QuadPart = static_cast<ULONGLONG>(-(SECOND_LOOK_DELAY_MS * 10000LL));

		FILETIME due_time;
		due_time.dwLowDateTime = due.LowPart;
		due_time.dwHighDateTime = due.HighPart;

		SetThreadpoolTimer(timer, &due_time, 0, 500);
	}
}

void WINAPI WifiSignalWatcher::OnWlanNotification(PWLAN_NOTIFICATION_DATA data, PVOID context)
{
	if (data == nullptr || context == nullptr)
		return;

	bool relevant = false;

	if (data->NotificationSource == WLAN_NOTIFICATION_SOURCE_MSM)
	{
		switch (data->NotificationCode)
		{
		case wlan_notification_msm_signal_quality_change:
		case wlan_notification_msm_connected:
		case wlan_notification_msm_disconnected:
		case wlan_notification_msm_roaming_end:
			relevant = true;
			break;
		default:
			break;
		}
	}
	else if (data->NotificationSource == WLAN_NOTIFICATION_SOURCE_ACM)
	{
		switch (data->NotificationCode)
		{
		case wlan_notification_acm_connection_complete:
		case wlan_notification_acm_disconnected:
			relevant = true;
			break;
		default:
			break;
		}
	}

	//Never do the actual work in here: this is a thread of the WLAN API
	if (relevant)
		static_cast<WifiSignalWatcher*>(context)->RequestRefresh();
}

void CALLBACK WifiSignalWatcher::OnWork(PTP_CALLBACK_INSTANCE, PVOID context, PTP_WORK)
{
	static_cast<WifiSignalWatcher*>(context)->InvokeCallback();
}

void CALLBACK WifiSignalWatcher::OnTimer(PTP_CALLBACK_INSTANCE, PVOID context, PTP_TIMER)
{
	static_cast<WifiSignalWatcher*>(context)->InvokeCallback();
}

void WifiSignalWatcher::InvokeCallback()
{
	std::lock_guard lock(callbackLock);

	if (callback)
		callback();
}
