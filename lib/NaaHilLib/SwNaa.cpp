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

#include "SwNaa.h"
#include <cstdlib>
#include <cstring>
#include <iostream>

std::atomic<sig_atomic_t> SwNaa::stopRequested_ { 0 };
SwNaa                    *SwNaa::instance_ = nullptr;

void SwNaa::handleShutdownSignal(int /*signo*/) { stopRequested_.store(1, std::memory_order_relaxed); }

int SwNaa::installSignalHandlers()
{
  struct sigaction sa {};
  sa.sa_handler = handleShutdownSignal;
  if (sigaction(SIGINT, &sa, nullptr) != 0)
  {
    return -1;
  }
  if (sigaction(SIGTERM, &sa, nullptr) != 0)
  {
    return -1;
  }
  return 0;
}

uint8_t SwNaa::rpcTrampoline(uint8_t fncode, struct naaice_communication_context *ctx)
{
  if (instance_ == nullptr)
  {
    ulog_error("SwNaa instance is null in rpcTrampoline.\n");
    return 1;
  }
  return instance_->dispatch(fncode, ctx);
}

uint8_t SwNaa::dispatch(uint8_t fncode, struct naaice_communication_context *ctx)
{
  // fncode == socket_id (starts at 1)
  // kernels are registered with capability_id (starts at 0) → capability_id = socket_id - 1
  const uint8_t capabilityId = fncode - 1;
  auto          it           = kernels_.find(capabilityId);
  if (it == kernels_.end())
  {
    // An answer would hand the client an unwritten result, and an exception cannot cross naaice's C
    // worker. Exiting drops the connection, so the client fails instead of using the buffer.
    std::cerr << "SwNaa: no kernel for fncode " << int(fncode) << " (capability " << int(capabilityId)
              << "), registered:";
    for (const auto &kernel: kernels_)
    {
      std::cerr << ' ' << int(kernel.first);
    }
    std::cerr << std::endl;
    std::_Exit(EXIT_FAILURE);
  }
  return it->second(ctx);
}

void SwNaa::registerKernel(uint8_t fncode, KernelFunc func)
{
  if (kernels_.count(fncode) > 0)
  {
    throw std::runtime_error("Fncode " + std::to_string(fncode) + " already registered");
  }
  kernels_[fncode] = std::move(func);
}

SwNaa::SwNaa(uint16_t port)
{
  if (instance_ != nullptr)
  {
    throw std::runtime_error("Only one SwNaa instance allowed");
  }
  instance_ = this;

  if (installSignalHandlers() != 0)
  {
    instance_ = nullptr;
    throw std::runtime_error("Failed to install signal handlers");
  }

  if (naaice_swnaa_init_master(&ctx_, port, &SwNaa::rpcTrampoline) != 0)
  {
    instance_ = nullptr;
    throw std::runtime_error("Failed to initialize SWNAA master context");
  }

  // Automatically register all statically registered kernels
  KernelRegistry::instance().registerAllAt(*this);
}

SwNaa::~SwNaa()
{
  cleanupMasterContext();
  instance_ = nullptr;
}

void SwNaa::run()
{
  while (!stopRequested_.load(std::memory_order_relaxed))
  {
    if (naaice_swnaa_poll_and_handle_connection_event(ctx_) != 0)
    {
      if (!stopRequested_.load(std::memory_order_relaxed))
      {
        throw std::runtime_error("Failed to handle connection event.");
      }
    }
  }
}

void SwNaa::stop() { stopRequested_.store(1, std::memory_order_relaxed); }

void SwNaa::cleanupMasterContext()
{
  if (ctx_ == nullptr)
  {
    return;
  }

  if (ctx_->master != nullptr)
  {
    if (ctx_->master->id != nullptr)
    {
      rdma_destroy_id(ctx_->master->id);
    }
    if (ctx_->master->ev_channel != nullptr)
    {
      rdma_destroy_event_channel(ctx_->master->ev_channel);
    }
  }

  pthread_mutex_destroy(&ctx_->lock);
  free(ctx_->master);
  free(ctx_->con_mng);
  free(ctx_);
  ctx_ = nullptr;
}