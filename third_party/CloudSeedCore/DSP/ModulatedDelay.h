/*
Copyright (c) 2024 Ghost Note Engineering Ltd

Permission is hereby granted, free of charge, to any person obtaining a copy of
this software and associated documentation files (the "Software"), to deal in
the Software without restriction, including without limitation the rights to
use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies
of the Software, and to permit persons to whom the Software is furnished to do
so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
THE SOFTWARE.
*/

#pragma once

#include "ModulatedDelay.h"
#include "Utils.h"
#include <algorithm>
#include <vector>
#include <stdint.h>
#include <cmath>

namespace Cloudseed
{
#ifndef SK_MODSIN
#define SK_MODSIN
// syntkiestra patch 7: polynomial sine for the slow delay modulation (std::sin dominated the profile)
inline double ModSin(double phase)
{
	double t = phase - std::floor(phase);
	t = t < 0.5 ? t : t - 1.0;
	const double y = 8.0 * t - 16.0 * t * std::fabs(t);
	return 0.225 * (y * std::fabs(y) - y) + y;
}
#endif

	class ModulatedDelay
	{
	private:

		static const int ModulationUpdateRate = 8;
		// sized by Allocate() for the sample rate (syntkiestra patch 6); was a fixed 384000 floats
		int DelayBufferSize = 4096;
		std::vector<float> delayBuffer = std::vector<float> (4096, 0.0f);
		int writeIndex;
		int readIndexA;
		int readIndexB;
		uint64_t samplesProcessed;

		float modPhase;
		float initPhase;   // syntkiestra patch 8: ClearBuffers restarts the modulation, so a cleared reverb always sounds the same
		float gainA;
		float gainB;

	public:
		int SampleDelay;

		float ModAmount;
		float ModRate;

		ModulatedDelay()
		{
			writeIndex = 0;
			readIndexA = 0;
			readIndexB = 0;
			samplesProcessed = 0;

			modPhase = initPhase = 0.01 + 0.98 * (Cloudseed::DeterministicUnitRandom());
			gainA = 0;
			gainB = 0;

			SampleDelay = 100;
			ModAmount = 0.0;
			ModRate = 0.0;

			Update();
		}

		void Process(float* input, float* output, int bufSize)
		{
			for (int i = 0; i < bufSize; i++)
			{
				if (samplesProcessed >= ModulationUpdateRate)
				{
					Update();
					samplesProcessed = 0;
				}

				delayBuffer[writeIndex] = input[i];
				output[i] = delayBuffer[readIndexA] * gainA + delayBuffer[readIndexB] * gainB;

				writeIndex++;
				readIndexA++;
				readIndexB++;
				if (writeIndex >= DelayBufferSize) writeIndex -= DelayBufferSize;
				if (readIndexA >= DelayBufferSize) readIndexA -= DelayBufferSize;
				if (readIndexB >= DelayBufferSize) readIndexB -= DelayBufferSize;
				samplesProcessed++;
			}
		}

		void ClearBuffers()
		{
			Utils::ZeroBuffer(delayBuffer.data(), DelayBufferSize);
			modPhase = initPhase; samplesProcessed = 0;
			Update();
		}

		// Not real-time safe: call from prepare
		void Allocate(int size)
		{
			DelayBufferSize = std::max(size, 64);
			delayBuffer.assign((size_t)DelayBufferSize, 0.0f);
			writeIndex = 0;
			Update();
		}


	private:
		void Update()
		{
			modPhase += ModRate * ModulationUpdateRate;
			if (modPhase > 1)
				modPhase = std::fmod(modPhase, 1.0);

			auto mod = ModSin(modPhase);
			auto totalDelay = SampleDelay + ModAmount * mod;
			if (totalDelay > DelayBufferSize - 2) totalDelay = DelayBufferSize - 2;
			if (totalDelay < 0) totalDelay = 0;

			auto delayA = (int)totalDelay;
			auto delayB = (int)totalDelay + 1;

			auto partial = totalDelay - delayA;

			gainA = 1 - partial;
			gainB = partial;

			readIndexA = writeIndex - delayA;
			readIndexB = writeIndex - delayB;
			if (readIndexA < 0) readIndexA += DelayBufferSize;
			if (readIndexB < 0) readIndexB += DelayBufferSize;
		}
	};
}
