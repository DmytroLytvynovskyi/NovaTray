#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Media.Control.h>

using namespace winrt::Windows::Media::Control;

const wchar_t* pauseMedia() noexcept {
    try {
        auto request = GlobalSystemMediaTransportControlsSessionManager::RequestAsync();
        if (request.wait_for(std::chrono::seconds(2)) != winrt::Windows::Foundation::AsyncStatus::Completed)
            return L"Media session unavailable";
        auto session = request.GetResults().GetCurrentSession();
        if (!session) return L"No current media session";
        auto playback = session.GetPlaybackInfo();
        if (!playback || playback.PlaybackStatus() != GlobalSystemMediaTransportControlsSessionPlaybackStatus::Playing)
            return L"Media already stopped or paused";
        if (!playback.Controls().IsPauseEnabled()) return L"Pause unavailable";
        auto pause = session.TryPauseAsync();
        if (pause.wait_for(std::chrono::seconds(2)) == winrt::Windows::Foundation::AsyncStatus::Completed &&
            pause.GetResults()) return L"Media paused";
    } catch (const winrt::hresult_error&) {
        return L"Media control unavailable";
    }
    return L"Media pause failed";
}
