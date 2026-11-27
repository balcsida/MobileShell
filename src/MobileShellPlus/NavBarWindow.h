#pragma once
#include "pch.h"
#include "BaseWindow.h"
#include "Utils.h"
#include "Wnf.h"
#include <functional>

#pragma once
class NavBarWindow : public BaseWindow
{
	//const
	int const navBarHeight = 48;
	UINT appbarMessageId = -1;
	FrameworkElement base = nullptr;
	FrameworkElement child = nullptr;

	winrt::Windows::UI::Core::CoreDispatcher xamlDispatcher = nullptr;
	std::function<void()> exitRequested;

public:
	explicit NavBarWindow(const HINSTANCE hInstance) : BaseWindow(hInstance)
	{
		Configure();
	}

	UIElement BuildUIElement() override;
	void HandleRotation(const FrameworkElement& base, const FrameworkElement& child);
	void SendHapticFeedback();
	void SetupHaptics();
	void SetupAppBar(bool istabletmode);

	//Explorer forgets every app bar when it restarts: register again on the next SetupAppBar
	void ResetAppBar() { appbarMessageId = -1; }

	//Called (on the UI thread) when the user taps the exit button
	void SetExitRequestedHandler(std::function<void()> handler) { exitRequested = std::move(handler); }

private:
	void OnDisplayChange() override
	{
		Configure();

		if (Wnf::IsTabletMode() || Utils::IsWindows11())
			SetupAppBar(true);
	}
	
	void OnDpiChanged(const double& dpi) override
	{
		Configure();

		if (Wnf::IsTabletMode() || Utils::IsWindows11())
			SetupAppBar(true);
	}

	void Configure()
	{
		Utils::GetMonitorSizeAndDpiFromWindow(this->hwndParent,
			&this->effectiveDpi,
			&this->monitorHeight,
			&this->monitorWidth);

		const auto orientation = Utils::GetCurrentOrientation();

		if (orientation == DMDO_DEFAULT || orientation == DMDO_180)
		{
			SetSize(monitorWidth, std::ceil(navBarHeight * effectiveDpi), effectiveDpi);
			SetPosition(0, std::ceil(monitorHeight - (navBarHeight * effectiveDpi)));
		}
		else if (orientation == DMDO_90)
		{
			SetSize(std::ceil(navBarHeight * effectiveDpi), monitorHeight, effectiveDpi);
			SetPosition(0, 0);
		}
		else if (orientation == DMDO_270)
		{
			SetSize(std::ceil(navBarHeight * effectiveDpi), monitorHeight, effectiveDpi);
			SetPosition(monitorWidth - (navBarHeight * effectiveDpi), 0);
		}
	}
};

