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

#include "NaaPool.h"
#include "SwNaa.h"

#include <array>
#include <chrono>
#include <iostream>
#include <string>

// The kernel adds a constant, so a transfer that returns the input unchanged still fails.
static constexpr int16_t ECHO_OFFSET = 7;
static constexpr int     ECHO_SIZE   = 64 * 64;

class EchoNaa : public BaseNaa
{
public:
  static constexpr int CAPABILITY_ID = HIL_DCT2;

  explicit EchoNaa(NaaAcceleratorAddress address) : BaseNaa(address, 1, 1)
  {
    capability_id_ = CAPABILITY_ID;
    socket_id_     = address.socket_id;
  }

  std::array<int16_t, ECHO_SIZE> input {};
  std::array<int16_t, ECHO_SIZE> output {};

private:
  void initParams_() override
  {
    inPara_[0]  = { input.data(), sizeof(input), false };
    outPara_[0] = { output.data(), sizeof(output), false };
  }
};

static uint8_t echoKernel(naaice_communication_context *ctx)
{
  if (ctx->no_local_mrs != 2)
  {
    return 1;
  }
  const auto *in  = reinterpret_cast<const int16_t *>(ctx->mr_local_data[0].addr);
  auto       *out = reinterpret_cast<int16_t *>(ctx->mr_local_data[1].addr);
  for (int i = 0; i < ECHO_SIZE; i++)
  {
    out[i] = static_cast<int16_t>(in[i] + ECHO_OFFSET);
  }
  return 0;
}

static int runServer()
{
  // ulog defaults to trace, and naaice traces every poll.
  ulog_output_level_set_all(ULOG_LEVEL_ERROR);
  SwNaa server(SERVER_CONNECTION_PORT);
  server.registerKernel(EchoNaa::CAPABILITY_ID, echoKernel);
  server.run();
  return 0;
}

static int runClient(int rounds)
{
  NaaPool::GetInstance().setNaaMode(NAA_HIL_ENABLED);
  NaaAcceleratorGuard<EchoNaa> naa;
  naa.acquire();
  if (!naa.isValid())
  {
    std::cerr << "no accelerator acquired, check NAA_HIL_CONFIG\n";
    return 1;
  }
  naa->init();

  std::vector<uint32_t> bytes { sizeof(naa->input) };
  uint8_t               immediate[3] = { 0, 0, 0 };
  for (int round = 0; round < rounds; round++)
  {
    for (int i = 0; i < ECHO_SIZE; i++)
    {
      naa->input[i] = static_cast<int16_t>(i * (round + 1));
    }
    naa->invoke(immediate, bytes);
    const naa_status status = naa->busyWait();
    if (status.user_immediate != 0)
    {
      std::cerr << "round " << round << ": kernel returned " << int(status.user_immediate) << "\n";
      return 1;
    }
    for (int i = 0; i < ECHO_SIZE; i++)
    {
      if (naa->output[i] != static_cast<int16_t>(naa->input[i] + ECHO_OFFSET))
      {
        std::cerr << "round " << round << ": mismatch at " << i << "\n";
        return 1;
      }
    }
  }
  std::cout << rounds << " round trips of " << sizeof(naa->input) << " bytes verified\n";
  return 0;
}

// NAA_HIL_CONFIG points the client at a socket without a kernel. The call must throw, and a result
// here means a wrong configuration would go unnoticed.
static int runClientWithoutKernel()
{
  NaaPool::GetInstance().setNaaMode(NAA_HIL_ENABLED);
  NaaAcceleratorGuard<EchoNaa> naa;
  naa.acquire();
  naa->init();
  std::vector<uint32_t> bytes { sizeof(naa->input) };
  uint8_t               immediate[3] = { 0, 0, 0 };
  const auto            start        = std::chrono::steady_clock::now();
  try
  {
    naa->invoke(immediate, bytes);
    naa->busyWait();
  }
  catch (const std::exception &e)
  {
    const auto ms =
      std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
    std::cout << "call without a kernel failed after " << ms << " ms: " << e.what() << "\n";
    return 0;
  }
  std::cerr << "call without a kernel returned a result\n";
  return 1;
}

int main(int argc, char *argv[])
{
  const std::string role = argc > 1 ? argv[1] : "";
  try
  {
    if (role == "server")
    {
      return runServer();
    }
    if (role == "client")
    {
      return runClient(argc > 2 ? std::stoi(argv[2]) : 100);
    }
    if (role == "client-without-kernel")
    {
      return runClientWithoutKernel();
    }
  }
  catch (const std::exception &e)
  {
    std::cerr << e.what() << "\n";
    return 1;
  }
  std::cerr << "usage: " << argv[0] << " server | client [rounds] | client-without-kernel\n";
  return 2;
}
