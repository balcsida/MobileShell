#include "pch.h"
#include "Wnf.h"
#include "Utils.h"
#include "BaseWindow.h"
#include "NavBarWindow.h"
#include "StatusBarWindow.h"
#include "NotificationMover.h"
#include "WifiSignalWatcher.h"
#include "winrt/Windows.Networking.Connectivity.h"
#include "winrt/Windows.System.Power.h"
#include "winrt/Windows.Devices.Radios.h"
#include "winrt/Windows.Devices.Bluetooth.h"
#include "winrt/Windows.Devices.Enumeration.h"
#include "winrt/Windows.Devices.WiFi.h"
#include "winrt/Windows.ApplicationModel.Calls.h"
#include <Windows.h>
#include <iostream>
#include <memory>
#include <mutex>
#include "NotificationWindow.h"
#include "dxgi.h"
#include "dxgi1_6.h"

#pragma comment(lib, "dxgi.lib")

using namespace winrt;
using namespace Windows::Foundation;
using namespace Windows::UI::Xaml::Hosting;
using namespace Windows::System::Power;
using namespace Windows::Media::Playback;
using namespace Windows::Devices::Radios;
using namespace Windows::Networking::Connectivity;
using namespace Windows::ApplicationModel::Calls;

namespace
{
	//Messages for the controller window. They are how other threads get work onto the UI thread.
	constexpr UINT WM_APP_TABLET_MODE_CHANGED = WM_APP + 1; //wParam: is tablet mode
	constexpr UINT WM_APP_EXIT_REQUESTED = WM_APP + 2;

	constexpr UINT_PTR HEAL_TIMER_ID = 1;
	constexpr UINT HEAL_TIMER_INTERVAL_MS = 5000;

	//How long the cellular lines may take to enumerate before we start without them
	constexpr DWORD PHONE_LINES_TIMEOUT_MS = 10000;

	constexpr auto CONTROLLER_WINDOW_CLASS = L"MobileShellController";

	//Windows 11 has no tablet mode: there the shell is always shown
	bool ShouldShowShell(bool is_tablet_mode)
	{
		return is_tablet_mode || Utils::IsWindows11();
	}

	//From 0 to 5. Safe to call from any thread.
	unsigned char QueryWifiSignalBars()
	{
		try
		{
			const auto profile = NetworkInformation::GetInternetConnectionProfile();

			if (profile != nullptr && profile.IsWlanConnectionProfile())
			{
				if (const auto bars = profile.GetSignalBars())
					return bars.Value();
			}
		}
		catch (hresult_error const&)
		{
			//The profile can go away while we look at it
		}

		//Not connected through Wi-Fi (or not connected at all)
		return 0;
	}

	std::vector<PhoneLine> GetPhoneLines()
	{
		//Shared with the event handlers below, which run on other threads and can
		//still fire after this function has returned.
		struct EnumerationState
		{
			std::mutex lock;
			std::vector<PhoneLine> lines;
			handle done{ CreateEvent(nullptr, TRUE, FALSE, nullptr) };
		};

		std::vector<PhoneLine> returned_lines;

		try
		{
			const auto state = std::make_shared<EnumerationState>();

			const PhoneCallStore store = PhoneCallManager::RequestStoreAsync().get();
			const auto watcher = store.RequestLineWatcher();

			const auto line_added = watcher.LineAdded(auto_revoke, [state](PhoneLineWatcher const&, PhoneLineWatcherEventArgs const& args)
				{
					const auto line = PhoneLine::FromIdAsync(args.LineId()).get();

					std::lock_guard guard(state->lock);
					state->lines.push_back(line);
				});

			const auto enumeration_completed = watcher.EnumerationCompleted(auto_revoke, [state](PhoneLineWatcher const&, IInspectable const&)
				{
					SetEvent(state->done.get());
				});

			const auto stopped = watcher.Stopped(auto_revoke, [state](PhoneLineWatcher const&, IInspectable const&)
				{
					SetEvent(state->done.get());
				});

			watcher.Start();
			WaitForSingleObject(state->done.get(), PHONE_LINES_TIMEOUT_MS);
			watcher.Stop();

			std::lock_guard guard(state->lock);

			for (const auto& phone_line : state->lines)
				if (phone_line != nullptr && phone_line.Transport() == PhoneLineTransport::Cellular)
					returned_lines.push_back(phone_line);
		}
		catch (hresult_error const&)
		{
			//No telephony on this device / Windows edition: simply no SIM indicators
		}

		return returned_lines;
	}

	void SetRadioStatus(StatusBarWindow& status_bar, Radio const& radio)
	{
		if (radio.Kind() == RadioKind::MobileBroadband)
		{
			//99%, not exactly sure --> Airplane mode
			if (radio.State() != RadioState::On && Utils::IsMobileCellularSupported())
			{
				status_bar.SetAirplaneMode(true);
			}
			else
			{
				status_bar.SetAirplaneMode(false);
			}
		}
		else if (radio.Kind() == RadioKind::Bluetooth)
		{
			if (radio.State() != RadioState::On)
			{
				status_bar.SetBluetooth(false);
			}
			else
			{
				status_bar.SetBluetooth(true);
			}
		}
		else if (radio.Kind() == RadioKind::WiFi)
		{
			if (radio.State() != RadioState::On)
			{
				status_bar.SetWiFi(false);
			}
			else
			{
				status_bar.SetWiFi(true);
			}
		}
	}
}

// Owns the two bars and everything that feeds them.
//
// Threading: this class lives on the UI thread, the one that runs the message
// loop, and that is the only thread that shows / hides the bars or touches the
// taskbar. The system calls back on other threads in two places, and those only
// do things that are safe from anywhere:
//  - OnWnfStateChanged posts a message to the controller window, or calls
//    StatusBarWindow setters
//  - the WinRT and Wi-Fi event handlers call StatusBarWindow setters
// (StatusBarWindow setters hand over to the XAML dispatcher themselves.)
class ShellController
{
public:
	explicit ShellController(HINSTANCE hInstance);

	ShellController(const ShellController&) = delete;
	ShellController& operator=(const ShellController&) = delete;

	//Runs the message loop until the shell is asked to quit, then puts the regular shell back
	int Run();

	//Any thread
	void OnWnfStateChanged(ULONG64 state_name, const void* buffer, ULONG buffer_size);

private:
	static LRESULT CALLBACK ControllerWndProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);
	LRESULT HandleMessage(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);

	void CreateControllerWindow(HINSTANCE hInstance);
	void SetShellVisible(bool visible);
	void OnTaskbarCreated();
	void Shutdown();

	void SetupPhoneLines();
	void SetupNetworkStatus();
	void SetupPowerManager();
	void SetupRadios();
	void SetupWifiSignal();

	std::unique_ptr<NavBarWindow> navBar;
	std::unique_ptr<StatusBarWindow> statusBar;

	//Hidden top-level window: receives our own messages, the timer and shell broadcasts
	HWND controllerWindow = nullptr;
	UINT taskbarCreatedMessage = 0;

	bool shellVisible = false;

	NotificationMover notificationMover;
	WifiSignalWatcher wifiSignalWatcher;

	//Kept alive for their events
	std::vector<Radio> radios;
	std::vector<PhoneLine> phoneLines;
};

// .imrsiv also REQUIRES IMAGE_DLLCHARACTERISTICS_FORCE_INTEGRITY, MEANING IT SHOULD BE SIGNED (also, Windows certificate) --> no window(s) on other ZBIDs
// Or we can cheat by launching a new (suspended) RuntimeBroker process and then inject a dll

int CALLBACK WinMain(_In_ HINSTANCE hInstance, _In_ HINSTANCE hPrevInstance, _In_ LPSTR lpCmdLine, _In_ int nCmdShow)
{
	//Useful to change on-the-fly dpi
	//SystemParametersInfo(SPI_SETLOGICALDPIOVERRIDE, 0, LPVOID(nullptr), 1);

	const auto m_singleInstanceMutex = CreateMutex(NULL, TRUE, L"MobileShellPlus");

	if (m_singleInstanceMutex == NULL || GetLastError() == ERROR_ALREADY_EXISTS) {
		MessageBox(NULL, L"MobileShell is already open, switch to tablet mode to see it!", L"uWu", 0);
		return 0;
	}

	DXGIDeclareAdapterRemovalSupport();
	auto res = SetProcessShutdownParameters(1, SHUTDOWN_NORETRY);

	init_apartment();

	auto windows_xaml_manager = WindowsXamlManager::InitializeForCurrentThread();

	ShellController controller(hInstance);
	const auto exit_code = controller.Run();

	//The regular shell is back at this point. The system can still be calling us
	//on its own threads (WNF, radio, power, telephony...), and there is no way to
	//wait for all of those: leave without tearing down what they use.
	ExitProcess(static_cast<UINT>(exit_code));
}

ShellController::ShellController(HINSTANCE hInstance)
{
	navBar = std::make_unique<NavBarWindow>(hInstance);
	statusBar = std::make_unique<StatusBarWindow>(hInstance);

	statusBar->PreBuild();
	navBar->PreBuild();

	CreateControllerWindow(hInstance);

	navBar->SetExitRequestedHandler([hwnd = controllerWindow]()
		{
			PostMessage(hwnd, WM_APP_EXIT_REQUESTED, 0, 0);
		});

	if (ShouldShowShell(Wnf::IsTabletMode()))
		SetShellVisible(true);

	const auto context = reinterpret_cast<intptr_t>(this);

	Wnf::SubscribeWnf(WNF_TMCN_ISTABLETMODE, WnfCallback, context);
	Wnf::SubscribeWnf(WNF_SHEL_NOTIFICATIONS, WnfCallback, context);
	Wnf::SubscribeWnf(WNF_SHEL_QUIETHOURS_ACTIVE_PROFILE_CHANGED, WnfCallback, context);
	Wnf::SubscribeWnf(WNF_CELL_SIGNAL_STRENGTH_BARS_CAN0, WnfCallback, context);
	Wnf::SubscribeWnf(WNF_CELL_SIGNAL_STRENGTH_BARS_CAN1, WnfCallback, context);

	SetupPhoneLines();
	SetupNetworkStatus();
	SetupPowerManager();
	SetupRadios();
	navBar->SetupHaptics();
	SetupWifiSignal();

	//Safety net: puts the bars back should something have displaced them
	SetTimer(controllerWindow, HEAL_TIMER_ID, HEAL_TIMER_INTERVAL_MS, nullptr);
}

int ShellController::Run()
{
	MSG msg;
	while (GetMessage(&msg, nullptr, 0, 0))
	{
		TranslateMessage(&msg);
		DispatchMessage(&msg);
	}

	Shutdown();

	return int(msg.wParam);
}

void ShellController::Shutdown()
{
	KillTimer(controllerWindow, HEAL_TIMER_ID);
	wifiSignalWatcher.Stop();

	if (shellVisible)
		SetShellVisible(false);

	notificationMover.SetEnabled(false);
}

void ShellController::CreateControllerWindow(HINSTANCE hInstance)
{
	WNDCLASS window_class = {};
	window_class.lpfnWndProc = ControllerWndProc;
	window_class.hInstance = hInstance;
	window_class.lpszClassName = CONTROLLER_WINDOW_CLASS;
	RegisterClass(&window_class);

	//Explorer broadcasts this when it (re)creates the taskbar
	taskbarCreatedMessage = RegisterWindowMessage(L"TaskbarCreated");

	//Never shown. Top-level rather than message-only, as message-only windows don't get broadcasts.
	controllerWindow = CreateWindowEx(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, CONTROLLER_WINDOW_CLASS, L"MobileShell",
		WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, hInstance, this);

	if (controllerWindow == nullptr)
		throw_last_error();
}

LRESULT CALLBACK ShellController::ControllerWndProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
{
	if (message == WM_NCCREATE)
	{
		const auto self = static_cast<ShellController*>(reinterpret_cast<CREATESTRUCT*>(lParam)->lpCreateParams);
		SetWindowLongPtr(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
	}
	else if (const auto self = reinterpret_cast<ShellController*>(GetWindowLongPtr(hwnd, GWLP_USERDATA)))
	{
		return self->HandleMessage(hwnd, message, wParam, lParam);
	}

	return DefWindowProc(hwnd, message, wParam, lParam);
}

LRESULT ShellController::HandleMessage(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
{
	if (taskbarCreatedMessage != 0 && message == taskbarCreatedMessage)
	{
		OnTaskbarCreated();
		return 0;
	}

	switch (message)
	{
	case WM_APP_TABLET_MODE_CHANGED:
		SetShellVisible(ShouldShowShell(wParam != 0));
		return 0;

	case WM_TIMER:
		if (wParam == HEAL_TIMER_ID)
		{
			if (ShouldShowShell(Wnf::IsTabletMode()))
			{
				SetShellVisible(true);
				//ForceFullCoverStartScreen();
			}

			return 0;
		}
		break;

	case WM_APP_EXIT_REQUESTED:
	case WM_CLOSE:
		//Run() takes it from here
		PostQuitMessage(0);
		return 0;

	default:
		break;
	}

	return DefWindowProc(hwnd, message, wParam, lParam);
}

void ShellController::SetShellVisible(bool visible)
{
	if (visible)
	{
		//Utils::RemoveWinGestures();
		//Utils::SetWinTaskbarIcons(WinTaskbarIconSize::TSB_SMALL);
		Utils::SetWinTaskbarState(WinTaskbarState::AutoHide);
		Utils::SetWinTaskbarVisible(false);

		statusBar->SetupAppBar(true);
		navBar->SetupAppBar(true);

		statusBar->Show();
		navBar->Show();
	}
	else
	{
		//Utils::SetWinTaskbarIcons(WinTaskbarIconSize::TSB_NORMAL);
		Utils::SetWinTaskbarState(WinTaskbarState::OnTop);
		Utils::SetWinTaskbarVisible(true);

		statusBar->SetupAppBar(false);
		navBar->SetupAppBar(false);

		statusBar->Hide();
		navBar->Hide();
	}

	shellVisible = visible;

	//Toasts only belong at the top of the screen while the bars are there
	notificationMover.SetEnabled(visible);
	notificationMover.Refresh();
}

void ShellController::OnTaskbarCreated()
{
	//Explorer was (re)started. It has lost our app bars, so the space for them is
	//no longer reserved, and its brand new taskbar is visible again.
	statusBar->ResetAppBar();
	navBar->ResetAppBar();

	if (ShouldShowShell(Wnf::IsTabletMode()))
		SetShellVisible(true);
}

void ForceFullCoverStartScreen()
{
	RECT rect = { 0 };
	SystemParametersInfo(SPI_GETWORKAREA, 0, &rect, 0);

	const auto hwnd = FindWindowEx(nullptr, nullptr, L"Windows.UI.Core.CoreWindow", L"Start");
	if (hwnd)
	{
		SetWindowPos(hwnd, nullptr, rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top, SWP_NOSENDCHANGING);
	}
}

void ShellController::SetupPhoneLines()
{
	phoneLines = GetPhoneLines();

	const auto status_bar = statusBar.get();

	if (phoneLines.size() > 1)
		status_bar->SetDualSim();

	for (const auto& phone_line : phoneLines)
	{
		if (phone_line.CellularDetails().SimSlotIndex() == 0)
			status_bar->UpdateSim1(phone_line);
		else if (phone_line.CellularDetails().SimSlotIndex() == 1)
			status_bar->UpdateSim2(phone_line);

		/*int index = static_cast<int>(phone_line.NetworkState());
		MessageBoxA(NULL, std::to_string(index).c_str(), "OWO", 0);*/

		phone_line.LineChanged([status_bar](PhoneLine const& o, IInspectable const&)
			{
				if (o.CellularDetails().SimSlotIndex() == 0)
					status_bar->UpdateSim1(o);
				else if (o.CellularDetails().SimSlotIndex() == 1)
					status_bar->UpdateSim2(o);
			});
	}
}

void ShellController::SetupPowerManager()
{
	const auto status_bar = statusBar.get();

	status_bar->UpdateBatteryPercentage();

	PowerManager::BatteryStatusChanged([status_bar](IInspectable const&, IInspectable const&)
		{
			status_bar->UpdateBatteryPercentage();
		});

	PowerManager::EnergySaverStatusChanged([status_bar](IInspectable const&, IInspectable const&)
		{
			status_bar->UpdateBatteryPercentage();
		});

	PowerManager::RemainingChargePercentChanged([status_bar](IInspectable const&, IInspectable const&)
		{
			status_bar->UpdateBatteryPercentage();
		});
}

void ShellController::SetupRadios()
{
	const auto status_bar = statusBar.get();

	const auto found_radios = Radio::GetRadiosAsync().get();

	for (const auto& item : found_radios)
	{
		item.StateChanged([status_bar](Radio const& radio, IInspectable const&)
			{
				SetRadioStatus(*status_bar, radio);
			});

		radios.push_back(item);
		SetRadioStatus(*status_bar, item);
	}

	/*const hstring filter = Windows::Devices::Bluetooth::BluetoothDevice::GetDeviceSelector();
	auto test = Windows::Devices::Enumeration::DeviceInformation::FindAllAsync(filter).get();*/
}

void ShellController::SetupNetworkStatus()
{
	//Connected / disconnected / switched network: have the Wi-Fi signal looked at again.
	//(If the profile is a WWAN one, things become more interesting. Not handled yet.)
	NetworkInformation::NetworkStatusChanged([this](IInspectable const&)
		{
			wifiSignalWatcher.RequestRefresh();
		});
}

void ShellController::SetupWifiSignal()
{
	//Runs on a thread pool thread, one call at a time
	wifiSignalWatcher.Start([status_bar = statusBar.get(), last_bars = -1]() mutable
		{
			const int bars = QueryWifiSignalBars();

			if (bars == last_bars)
				return;

			last_bars = bars;
			status_bar->SetWiFiSignal(static_cast<unsigned char>(bars));
		});
}

void ShellController::OnWnfStateChanged(const ULONG64 state_name, const void* buffer, const ULONG buffer_size)
{
	//Every state handled here is at least a byte, most of them a DWORD
	if (buffer == nullptr || buffer_size == 0)
		return;

	const auto bytes = static_cast<const byte*>(buffer);

	const auto read_dword = [&]() -> DWORD
	{
		DWORD value = 0;
		memcpy(&value, bytes, buffer_size < sizeof(value) ? buffer_size : sizeof(value));
		return value;
	};

	if (state_name == WNF_TMCN_ISTABLETMODE)
	{
		//Showing and hiding the shell is the UI thread's job
		PostMessage(controllerWindow, WM_APP_TABLET_MODE_CHANGED, Wnf::ToBool(bytes) ? TRUE : FALSE, 0);
	}
	else if (state_name == WNF_SHEL_NOTIFICATIONS)
	{
		statusBar->SetNotifications(static_cast<int>(read_dword()));
	}
	else if (state_name == WNF_SHEL_QUIETHOURS_ACTIVE_PROFILE_CHANGED)
	{
		const auto profile_state = read_dword();

		FocusAssistStatus fas = FocusAssistStatus::Off;

		if (profile_state == 0x0)
			fas = FocusAssistStatus::Off;
		else if (profile_state == 0x1)
			fas = FocusAssistStatus::PriorityOnly;
		else if (profile_state == 0x2)
			fas = FocusAssistStatus::AlarmsOnly;

		statusBar->SetFocusAssist(fas);
	}
	else if (state_name == WNF_LFS_STATE)
	{
		statusBar->SetLocation(Wnf::ToBool(bytes));
	}
	else if (state_name == WNF_VPN_CLIENT_CONNECTIVITY_STATUS)
	{
		//TODO: it's more than bool. It's a structure. Needs RE
		/*const auto is_vpn_connection_established = Wnf::ToBool(wnf_state_buffer.data());
		statusBar->SetVPN(is_vpn_connection_established);*/
	}
	else if (state_name == WNF_CELL_SIGNAL_STRENGTH_BARS_CAN0)
	{
		statusBar->SetSim1Signal(static_cast<unsigned char>(read_dword()));
	}
	else if (state_name == WNF_CELL_SIGNAL_STRENGTH_BARS_CAN1)
	{
		statusBar->SetSim2Signal(static_cast<unsigned char>(read_dword()));
	}
	else if (state_name == WNF_WIFI_CONNECTION_SCORE)
	{
		//lol, useless.
	}
	else if (state_name == WNF_SHEL_TOAST_PUBLISHED)
	{
		//Move notification window on top (experimental) | untested outside EN_* Windows locale

		//not working. lol.
	}
}

//Called by the system on one of its own threads. The context is the ShellController.
NTSTATUS NTAPI WnfCallback(const ULONG64 state_name, void* p2, void* p3, void* callbackContext, void* buffer, ULONG bufferSize)
{
	if (const auto controller = static_cast<ShellController*>(callbackContext))
		controller->OnWnfStateChanged(state_name, buffer, bufferSize);

	return 0;
}
