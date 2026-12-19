#include "DesktopDuplicateApp.h"

#include <D3D11DuplicateEngine/D3D11DuplicateEngine/CommonTypes.h>
#include <D3D11Engine/Device/D3D11Device.h>
#include <D3D11ImageView/D3D11ImageView/TexturePoolTypes.h>

#include <Windows.h>

#include <cstdint> // for std::uint32_t, std::uint64_t
#include <iostream> // for std::cout
#include <mutex> // for std::lock_guard, std::mutex
#include <new> // for std::bad_alloc
#include <utility> // for std::move
#include <vector> // for std::vector

DesktopDuplicateApp::~DesktopDuplicateApp() noexcept
{
	(void)Shutdown();
}

HRESULT DesktopDuplicateApp::Initialize(HWND window)
{
	D3D11Engine::D3D11DeviceConfig config{};
	config.m_contextAccess = D3D11Engine::ContextAccess::Serialized;
	HRESULT result = m_device.Initialize(config);

	if (FAILED(result))
	{
		return result;
	}

	if (!m_capture.Initialize(m_device.GetDevice(), CaptureConfig{}, m_device.GetImmediateContextGate()))
	{
		Fail(m_capture.GetLastCaptureError());

		return GetResult();
	}

	result = m_view.SetRenderErrorCallback(OnRenderError, this);

	if (FAILED(result))
	{
		return result;
	}

	RECT bounds{};
	if (!GetClientRect(window, &bounds))
	{
		return HRESULT_FROM_WIN32(GetLastError());
	}

	result = m_view.Create(window, bounds);

	if (FAILED(result))
	{
		return result;
	}

	const auto count = m_capture.GetFramePoolCount();
	std::vector<D3D11ImageView::TexturePoolSlot> slots(count);
	m_pending.resize(count);

	for (std::uint32_t index = 0; index < count; ++index)
	{
		const HANDLE handle = m_capture.GetFramePoolSharedHandle(index);
		if (!handle)
		{
			return E_HANDLE;
		}

		slots[index] = { handle, FRAME_POOL_MUTEX_KEY, FRAME_POOL_MUTEX_KEY };
	}

	result = m_view.RegisterTexturePool(slots, OnReturned, this, m_generation);

	if (FAILED(result))
	{
		return result;
	}

	m_capture.SetFrameCaptureCallback(OnFrame, this);
	m_capture.SetCaptureEventCallback(OnCaptureError, this);

	if (!m_capture.StartThread())
	{
		Fail(m_capture.GetLastCaptureError());
	}

	return GetResult();
}

HRESULT DesktopDuplicateApp::Resize(const RECT& bounds) noexcept
{
	return m_view.GetWindow() ? m_view.SetBounds(bounds) : S_OK;
}

HRESULT DesktopDuplicateApp::Shutdown() noexcept
{
	if (!m_device.IsInitialized())
	{
		return GetResult();
	}

	// 생산을 멈춘 뒤 뷰어의 마지막 반환 콜백까지 기다려야 캡처 풀을 파괴할 수 있다.
	if (m_capture.IsInitialized())
	{
		m_capture.StopThread();
	}

	if (m_generation)
	{
		const HRESULT result = m_view.UnregisterTexturePool(m_generation);
		if (FAILED(result))
		{
			Fail(result);
		}
	}

	const HRESULT result = m_view.Destroy();
	if (FAILED(result))
	{
		Fail(result);
	}

	m_generation = 0;
	m_pending.clear();
	m_capture.Shutdown();
	m_device.Shutdown();

	return GetResult();
}

HRESULT DesktopDuplicateApp::GetResult() const noexcept
{
	return m_result.load();
}

std::uint64_t DesktopDuplicateApp::GetPresentedCount() const noexcept
{
	return m_view.GetPresentedFrameCount();
}

void DesktopDuplicateApp::PrintStats() const
{
	std::cout << "Output " << m_capture.GetOutputWidth() << "x" << m_capture.GetOutputHeight()
	          << " copied=" << m_copied.load() << " presented=" << GetPresentedCount() << '\n';
}

void DesktopDuplicateApp::OnFrame(void* user) noexcept
{
	auto& app = *static_cast<DesktopDuplicateApp*>(user);
	try
	{
		app.SubmitFrame();
	}
	catch (const std::bad_alloc&)
	{
		app.Fail(E_OUTOFMEMORY);
	}
	catch (...)
	{
		app.Fail(E_FAIL);
	}
}

void DesktopDuplicateApp::OnReturned(void* user, const D3D11ImageView::FrameReturnInfo& info) noexcept
{
	auto& app = *static_cast<DesktopDuplicateApp*>(user);
	std::lock_guard<std::mutex> lock(app.m_mutex);
	const auto& frame = info.m_frame;

	if (frame.m_poolGeneration != app.m_generation || frame.m_slotIndex >= app.m_pending.size())
	{
		app.Fail(E_UNEXPECTED);

		return;
	}

	auto& lease = app.m_pending[frame.m_slotIndex];
	if (!lease || lease.GetFrameId() != frame.m_sequence)
	{
		app.Fail(E_UNEXPECTED);

		return;
	}

	if (info.m_reason == D3D11ImageView::FrameReturnReason::Failed)
	{
		// 접근 권한이 불확실한 슬롯은 캡처 종료 전까지 반납하지 않는다.
		app.Fail(info.m_result);

		return;
	}

	if (info.m_reason == D3D11ImageView::FrameReturnReason::Copied)
	{
		++app.m_copied;
	}

	lease.Reset();
}

void DesktopDuplicateApp::OnCaptureError(CaptureEventCode, HRESULT result, void* user) noexcept
{
	static_cast<DesktopDuplicateApp*>(user)->Fail(result);
}

void DesktopDuplicateApp::OnRenderError(void* user, HRESULT result) noexcept
{
	static_cast<DesktopDuplicateApp*>(user)->Fail(result);
}

void DesktopDuplicateApp::SubmitFrame()
{
	if (FAILED(GetResult()))
	{
		return;
	}

	auto lease = m_capture.AcquireLatestFrame();
	if (!lease)
	{
		return;
	}

	const auto index = static_cast<std::uint32_t>(lease.GetSlotId());
	if (index >= m_pending.size())
	{
		Fail(E_UNEXPECTED);

		return;
	}

	const D3D11ImageView::SharedFrameId frame{ m_generation, index, lease.GetFrameId() };
	{
		// 제출 함수가 반환되기 전에 렌더 스레드에서 콜백을 실행할 수 있다.
		std::lock_guard<std::mutex> lock(m_mutex);
		if (m_pending[index])
		{
			return;
		}

		m_pending[index] = std::move(lease);
	}

	const HRESULT result = m_view.SubmitTextureFrame(frame);
	if (result != S_OK)
	{
		// 접수 실패 시 콜백이 없으므로 종료 과정에서 직접 회수한다.
		Fail(result);
	}
}

void DesktopDuplicateApp::Fail(HRESULT result) noexcept
{
	HRESULT expected = S_OK;
	m_result.compare_exchange_strong(expected, FAILED(result) ? result : E_FAIL);
}
