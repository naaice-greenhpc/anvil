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

#include <array>
#include <chrono>
#include <cstring>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <stdexcept>
#include <vector>

#include "naaice.h"
#include "naaice_ap2.h" // for using types
#include "NaaHilTypes.h"

struct NaaAcceleratorAddress
{
  std::string ip;         // NAA ip address
  int         socket_id;            // location on fpga
  int         capability_id;        // aka what does the accelerator socket, e.g. 1 = DCT, 2 = NNIP
  std::string accelerator_description;   // accelerator description as JSON or path to JSON file
  bool operator==(const NaaAcceleratorAddress &other) const { return ip == other.ip && socket_id == other.socket_id; };
};

struct ImmediateRecord
{
  std::array<uint8_t, 3> invoke_immediate { 0, 0, 0 };
  uint32_t               response_immediate { 0 };
  double                 rpc_time_ns { 0.0 };   // wall-clock round-trip latency of this invocation (0 if not measured)
  double                 hw_time_ns {
    0.0
  };   // hardware time derived from response_immediate cycles and the accelerator clock rate (0 if unknown)

  ImmediateRecord(std::array<uint8_t, 3> inv, uint32_t resp, double rpcTimeNs, double hwTimeNs)
    : invoke_immediate(inv)
    , response_immediate(resp)
    , rpc_time_ns(rpcTimeNs)
    , hw_time_ns(hwTimeNs)
  {}
};

// NAA (Network-attached accelerator) interface
struct INaa
{
  virtual ~INaa()                    = default;
  virtual void init()                = 0;
  virtual bool isInitialized() const = 0;
  virtual void invoke()              = 0;

  virtual void invoke(uint8_t immediateBytes[3], std::vector<uint32_t> &byteSizesSent) = 0;

  virtual naa_status wait()     = 0;
  virtual naa_status busyWait() = 0;
  virtual naa_status runWait()  = 0;
};

class BaseNaa : public INaa
{
public:
  static constexpr int EXPECTED_ITERATION_NUM = 10000;

  ~BaseNaa();
  BaseNaa(const BaseNaa &)            = delete;
  BaseNaa &operator=(const BaseNaa &) = delete;
  BaseNaa(BaseNaa &&)                 = delete;
  BaseNaa &operator=(BaseNaa &&)      = delete;

  bool isInitialized() const override { return initialized_; }

  void       init() override;
  void       invoke() override;
  void       invoke(uint8_t immediateBytes[3], std::vector<uint32_t> &byteSizesSent) override;
  naa_status wait() override;
  naa_status busyWait() override;

  naa_status runWait() override;
  naa_status runWait(uint8_t immediateBytes[3], std::vector<uint32_t> &byteSizesSent);

  NaaAcceleratorAddress getAddress() { return naaAcceleratorAddress_; }

  std::vector<uint32_t> getKernelCycleCounts() const
  {
    std::vector<uint32_t> counts;
    counts.reserve(immediateRecords_.size());
    for (const auto &rec: immediateRecords_)
    {
      counts.push_back(rec.response_immediate);
    }
    return counts;
  }

  double getMeanKernelCycleCount() const
  {
    if (immediateRecords_.empty())
    {
      return 0.0;
    }
    double sum = 0.0;
    for (const auto &rec: immediateRecords_)
    {
      sum += rec.response_immediate;
    }
    return sum / static_cast<double>(immediateRecords_.size());
  }

  void writeKernelCycleCountsToFile(const std::string &filePath) const;
  void writeInvocationRecordsToFile(const std::string &filePath) const;

protected:
  BaseNaa(NaaAcceleratorAddress address, int nInputs, int nOutputs);

  void                                 createHandle_();
  virtual void                         initParams_() = 0;
  template<typename T> naaice_mr_local toNaaLocalMr_(T *data, std::size_t n)
  {
    return naaice_mr_local { nullptr, reinterpret_cast<char *>(data), n * sizeof(T), false, false };
  };

  std::vector<naa_param_t>     inPara_;
  std::vector<naa_param_t>     outPara_;
  std::vector<ImmediateRecord> immediateRecords_;
  std::array<uint8_t, 3>       pendingInvokeImmediate_ { 0, 0, 0 };
  int                          capability_id_;
  int                          socket_id_;
  NaaAcceleratorAddress        naaAcceleratorAddress_;
  bool                         initialized_ { false };
  double clockRateHz_ { 0.0 };   // Hz; set by derived classes' initParams_() to enable hw-time conversion

private:
  naaice_communication_context *naa_comm_ctx_ {};
#ifdef NAA_ENABLE_RPC_TIMING
  std::chrono::steady_clock::time_point invokeStartTime_ {};
#endif
};