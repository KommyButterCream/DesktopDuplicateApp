#pragma once

#include <D3D11DuplicateEngine/D3D11DuplicateEngine/D3D11DuplicateEngine.h>
#include <D3D11DuplicateEngine/D3D11DuplicateEngine/FrameLease.h>
#include <D3D11Engine/Device/D3D11Device.h>
#include <D3D11ImageView/D3D11ImageView/ImageView.h>
#include <D3D11ImageView/D3D11ImageView/TexturePoolTypes.h>

#include <Windows.h>

#include <atomic> // for std::atomic, std::atomic_uint64_t
#include <cstdint> // for std::uint64_t
#include <mutex> // for std::mutex
#include <vector> // for std::vector

class DesktopDuplicateApp final
{
public:
	~DesktopDuplicateApp() noexcept;

	[[nodiscard]] HRESULT Initialize(HWND window);
	[[nodiscard]] HRESULT Resize(const RECT& bounds) noexcept;
	[[nodiscard]] HRESULT Shutdown() noexcept;
	[[nodiscard]] HRESULT GetResult() const noexcept;
	[[nodiscard]] std::uint64_t GetPresentedCount() const noexcept;
	void PrintStats() const;

private:
	static void OnFrame(void* user) noexcept;
	static void OnReturned(void* user, const D3D11ImageView::FrameReturnInfo& info) noexcept;
	static void OnCaptureError(CaptureEventCode code, HRESULT result, void* user) noexcept;
	static void OnRenderError(void* user, HRESULT result) noexcept;

	void SubmitFrame();
	void Fail(HRESULT result) noexcept;

	D3D11Engine::D3D11Device m_device;
	D3D11DuplicateEngine m_capture;
	D3D11ImageView::ImageView m_view;
	std::mutex m_mutex;
	std::vector<FrameLease> m_pending;
	std::uint64_t m_generation = 0;
	std::atomic_uint64_t m_copied = 0;
	std::atomic<HRESULT> m_result = S_OK;
};
