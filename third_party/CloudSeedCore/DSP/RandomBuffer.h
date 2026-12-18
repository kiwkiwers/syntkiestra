/*
Copyright (c) 2024 Ghost Note Engineering Ltd. MIT License (see LICENSE).
Patched for syntkiestra: generation writes into caller-owned storage, so changing
parameters on the audio thread never allocates.
*/
#pragma once
#include <cstdint>

namespace Cloudseed
{
	class RandomBuffer
	{
	public:
		static void Generate(uint64_t seed, int count, float* output);
		static void Generate(uint64_t seed, int count, float crossSeed, float* output);
	};
}
