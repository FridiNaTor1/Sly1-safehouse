#pragma once
// A computer without any sound device (Windows): speech and films still need a voice, because the game waits for a line
// to end, and in an online session everybody waits for everybody. This one makes no sound and runs by the clock.
#include <xaudio2.h>
#include <algorithm>
#include <chrono>
class SilentSourceVoice final : public IXAudio2SourceVoice
{
	using Clock = std::chrono::steady_clock;
	const UINT32 m_rate;
	const uint64_t m_length;      // samples of the line from where it begins
	double m_ratio = 1.0, m_played = 0.0;
	float m_volume = 1.0f;
	bool m_running = false, m_flushed = false;
	Clock::time_point m_since{};
	~SilentSourceVoice() = default;
	double Played() const
	{
		const double now = m_running ? std::chrono::duration<double>(Clock::now() - m_since).count() * m_rate * m_ratio : 0.0;
		return (std::min)(static_cast<double>(m_length), m_played + now);
	}
	void Settle() { m_played = Played(); m_since = Clock::now(); }
public:
	SilentSourceVoice(UINT32 rate, uint64_t length) : m_rate(rate), m_length(length) {}
	STDMETHOD(Start)(UINT32, UINT32) override { Settle(); m_running = true; return S_OK; }
	STDMETHOD(Stop)(UINT32, UINT32) override { Settle(); m_running = false; return S_OK; }
	STDMETHOD_(void, GetState)(XAUDIO2_VOICE_STATE* state, UINT32) override
	{
		*state = {};
		state->SamplesPlayed = static_cast<UINT64>(Played());
		state->BuffersQueued = !m_flushed && state->SamplesPlayed < m_length ? 1 : 0;
	}
	STDMETHOD(SetFrequencyRatio)(float ratio, UINT32) override { Settle(); m_ratio = ratio; return S_OK; }
	STDMETHOD_(void, GetFrequencyRatio)(float* ratio) override { *ratio = static_cast<float>(m_ratio); }
	STDMETHOD(SetVolume)(float volume, UINT32) override { m_volume = volume; return S_OK; }
	STDMETHOD_(void, GetVolume)(float* volume) override { *volume = m_volume; }
	STDMETHOD(FlushSourceBuffers)() override { m_flushed = true; return S_OK; }
	STDMETHOD_(void, DestroyVoice)() override { delete this; }
	// Nothing to hear, so nothing to do.
	STDMETHOD(SubmitSourceBuffer)(const XAUDIO2_BUFFER*, const XAUDIO2_BUFFER_WMA*) override { return S_OK; }
	STDMETHOD(Discontinuity)() override { return S_OK; }
	STDMETHOD(ExitLoop)(UINT32) override { return S_OK; }
	STDMETHOD(SetSourceSampleRate)(UINT32) override { return S_OK; }
	STDMETHOD_(void, GetVoiceDetails)(XAUDIO2_VOICE_DETAILS* details) override { *details = {}; details->InputChannels = 1; details->InputSampleRate = m_rate; }
	STDMETHOD(SetOutputVoices)(const XAUDIO2_VOICE_SENDS*) override { return S_OK; }
	STDMETHOD(SetEffectChain)(const XAUDIO2_EFFECT_CHAIN*) override { return S_OK; }
	STDMETHOD(EnableEffect)(UINT32, UINT32) override { return S_OK; }
	STDMETHOD(DisableEffect)(UINT32, UINT32) override { return S_OK; }
	STDMETHOD_(void, GetEffectState)(UINT32, BOOL* enabled) override { *enabled = FALSE; }
	STDMETHOD(SetEffectParameters)(UINT32, const void*, UINT32, UINT32) override { return S_OK; }
	STDMETHOD(GetEffectParameters)(UINT32, void*, UINT32) override { return E_NOTIMPL; }
	STDMETHOD(SetFilterParameters)(const XAUDIO2_FILTER_PARAMETERS*, UINT32) override { return S_OK; }
	STDMETHOD_(void, GetFilterParameters)(XAUDIO2_FILTER_PARAMETERS* parameters) override { *parameters = {}; }
	STDMETHOD(SetOutputFilterParameters)(IXAudio2Voice*, const XAUDIO2_FILTER_PARAMETERS*, UINT32) override { return S_OK; }
	STDMETHOD_(void, GetOutputFilterParameters)(IXAudio2Voice*, XAUDIO2_FILTER_PARAMETERS* parameters) override { *parameters = {}; }
	STDMETHOD(SetChannelVolumes)(UINT32, const float*, UINT32) override { return S_OK; }
	STDMETHOD_(void, GetChannelVolumes)(UINT32 channels, float* volumes) override { std::fill_n(volumes, channels, 1.0f); }
	STDMETHOD(SetOutputMatrix)(IXAudio2Voice*, UINT32, UINT32, const float*, UINT32) override { return S_OK; }
	STDMETHOD_(void, GetOutputMatrix)(IXAudio2Voice*, UINT32 source, UINT32 destination, float* matrix) override { std::fill_n(matrix, source * destination, 0.0f); }
};
