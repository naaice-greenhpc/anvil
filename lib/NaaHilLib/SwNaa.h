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

#pragma once

#include <atomic>
#include <csignal>
#include <cstdint>
#include <functional>
#include <stdexcept>
#include <unordered_map>

#include "naaice_swnaa.h"

class SwNaa;

// Kernel Registry: Gathers all kernel registrations before main()
class KernelRegistry
{
public:
  using RegisterFunc = std::function<void(SwNaa &)>;

  static KernelRegistry &instance()
  {
    static KernelRegistry reg;
    return reg;
  }

  // Called by static objects in kernel files
  void add(RegisterFunc func) { registerers_.push_back(std::move(func)); }

  // Called once by the SwNaa constructor
  void registerAllAt(SwNaa &server)
  {
    for (auto &func: registerers_)
    {
      func(server);
    }
  }

private:
  KernelRegistry() = default;
  std::vector<RegisterFunc> registerers_;
};

// Helper structure for static auto-registration
struct KernelRegistrar
{
  explicit KernelRegistrar(KernelRegistry::RegisterFunc func) { KernelRegistry::instance().add(std::move(func)); }
};

class SwNaa
{
public:
  using KernelFunc = std::function<uint8_t(struct naaice_communication_context *)>;

  explicit SwNaa(uint16_t port);
  ~SwNaa();

  SwNaa(const SwNaa &)            = delete;
  SwNaa &operator=(const SwNaa &) = delete;
  SwNaa(SwNaa &&)                 = delete;
  SwNaa &operator=(SwNaa &&)      = delete;

  void run();
  void stop();

  void registerKernel(uint8_t fncode, KernelFunc func);

private:
  uint8_t        dispatch(uint8_t fncode, struct naaice_communication_context *ctx);
  static uint8_t rpcTrampoline(uint8_t fncode, struct naaice_communication_context *ctx);

  void        cleanupMasterContext();
  static void handleShutdownSignal(int signo);
  static int  installSignalHandlers();

  struct context                         *ctx_ = nullptr;
  std::unordered_map<uint8_t, KernelFunc> kernels_;

  static std::atomic<sig_atomic_t> stopRequested_;
  static SwNaa                    *instance_;
};