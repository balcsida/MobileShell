#pragma once
#include "pch.h"
#include <wlanapi.h>
#include <functional>
#include <mutex>
#include <shared_mutex>

// Tells when the Wi-Fi signal strength or connection may have changed, so the
// status bar doesn't have to poll for it.
//
// The WLAN service notifies us (signal quality changed, connected,
// disconnected, roamed); RequestRefresh() can be used to trigger the same thing
// by hand, for instance from other network events.
//
// The callback runs on a thread pool thread, never on the caller's thread and
// never twice at the same time. Start / Stop are meant to be called from one
// thread; RequestRefresh is safe from any thread.
class WifiSignalWatcher
{
public:
	WifiSignalWatcher() = default;
	~WifiSignalWatcher();

	WifiSignalWatcher(const WifiSignalWatcher&) = delete;
	WifiSignalWatcher& operator=(const WifiSignalWatcher&) = delete;

	//Also works without a WLAN service (desktops): then only RequestRefresh triggers the callback
	void Start(std::function<void()> onChanged);
	void Stop();

	void RequestRefresh();

	bool IsListeningToWlan() const { return wlanClient != nullptr; }

private:
	static void WINAPI OnWlanNotification(PWLAN_NOTIFICATION_DATA data, PVOID context);
	static void CALLBACK OnWork(PTP_CALLBACK_INSTANCE instance, PVOID context, PTP_WORK work);
	static void CALLBACK OnTimer(PTP_CALLBACK_INSTANCE instance, PVOID context, PTP_TIMER timer);

	void InvokeCallback();

	std::function<void()> callback;
	std::mutex callbackLock;       //serializes the callback

	std::shared_mutex stateLock;   //protects 'running' against Stop
	bool running = false;

	HANDLE wlanClient = nullptr;
	PTP_WORK work = nullptr;
	PTP_TIMER timer = nullptr;
};
