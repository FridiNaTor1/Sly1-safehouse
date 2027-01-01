// The SPU2's saturation for the platforms whose mix is FAudio's (Linux, macOS, Android, iOS; Windows has
// spu_reverb_xapo.h's SpuMixSaturator, the Switch's mixer writes 16 bits itself). The SPU2 adds its voices up in 16 bits
// and holds the sum at full scale; FAudio adds them up as floats without a limit and hands a sum over 1.0 to the
// system, whose own volume then turned it down instead of holding it: louder than the game can be.
#pragma once

#if !defined(_WIN32) && !defined(__SWITCH__)
#include <FAPOBase.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

inline void FAPOCALL SaturateSpuMix(void*, uint32_t, const FAPOProcessBufferParameters* input, uint32_t,
	FAPOProcessBufferParameters* output, int32_t enabled)
{
	constexpr float kSpuPositiveMaximum = 32767.0f / 32768.0f;
	const uint32_t count = input->ValidFrameCount * 2;
	const float* source = static_cast<const float*>(input->pBuffer);
	float* destination = static_cast<float*>(output->pBuffer);
	const FAPOBufferFlags flags = input->BufferFlags;
	output->ValidFrameCount = input->ValidFrameCount;
	output->BufferFlags = flags;
	if (flags == FAPO_BUFFER_SILENT || !enabled)
	{
		if (source != destination)
			std::memcpy(destination, source, count * sizeof(float));
		return;
	}
	for (uint32_t i = 0; i < count; ++i)
	{
		const float value = source[i];
		destination[i] = std::isfinite(value) ? std::clamp(value, -1.0f, kSpuPositiveMaximum) : 0.0f;
	}
}

// Puts the saturator behind a stereo voice's mix and its volume. Returns FAudio's status (0 is success).
inline uint32_t AddSpuMixSaturator(FAudioVoice* voice)
{
	static const FAPORegistrationProperties properties = {
		{}, {}, {}, 1, 0, FAPOBASE_DEFAULT_FLAG, 1, 1, 1, 1
	};
	FAPOBase* effect = new FAPOBase{};
	CreateFAPOBase(effect, &properties, nullptr, 0, 0);
	effect->base.Process = SaturateSpuMix;
	effect->Destructor = [](void* p) { delete static_cast<FAPOBase*>(p); };
	FAudioEffectDescriptor descriptor{ &effect->base, 1, 2 };
	const FAudioEffectChain chain{ 1, &descriptor };
	const uint32_t status = FAudioVoice_SetEffectChain(voice, &chain);
	FAPOBase_Release(effect); // (the voice holds its own reference)
	return status;
}
#endif
