//BSD 3-Clause License
//
//Copyright (c) 2026, Fraunhofer HHI
//
//Redistribution and use in source and binary forms, with or without
//modification, are permitted provided that the following conditions are met:
//
//1. Redistributions of source code must retain the above copyright notice, this
//   list of conditions and the following disclaimer.
//
//2. Redistributions in binary form must reproduce the above copyright notice,
//   this list of conditions and the following disclaimer in the documentation
//   and/or other materials provided with the distribution.
//
//3. Neither the name of the copyright holder nor the names of its
//   contributors may be used to endorse or promote products derived from
//   this software without specific prior written permission.
//
//THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
//AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
//IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
//DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE
//FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
//DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR
//SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER
//CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY,
//OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
//OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

#ifndef __NAAHILTYPES__
#define __NAAHILTYPES__

#define NAA_ALIGNMENT 64

// Measures per-invocation RPC round-trip latency (adds std::chrono calls to invoke()/wait()/busyWait()).
#define NAA_ENABLE_RPC_TIMING

// Checks every offloaded DCT2 result against the software transform (doubles the transform work).
// #define NAA_VERIFY_OFFLOAD
#define NAA_VERIFY_OFFLOAD_REPORTS 20

// The software kernel applies the hardware's VVC zero-out, so SWNAA and NAA_HIL_TEST reproduce the
// accelerator. Commented out, they keep all coefficients. The codec itself never zeroes out.
// #define NAA_DCT2_ZERO_OUT
#define NAA_DCT2_ZERO_OUT_SIZE 32
typedef enum
{
  NAA_HIL_DISABLED,   // default hardware in the loop (HIL) mode, using software without any changes
  NAA_HIL_ENABLED,    // using remote NAA HIL accelerator, either real NAA or software NAA
  NAA_HIL_TEST        // using local software implementation without transport (for unit tests or local verfication)
} NaaHilMode;

typedef enum
{
  HIL_NNIP_CONFIG,
  HIL_NNIP,
  HIL_DCT2
} NaaCapabilities;

#endif // __NAAHILTYPES__