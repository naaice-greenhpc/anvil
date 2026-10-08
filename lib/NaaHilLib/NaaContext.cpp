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
#include <cstdlib>
#include <fstream>

// A call that ends in any other state carries no result, even when the response arrived.
static void throwUnlessFinished(naaice_communication_state state)
{
  if (state != NAAICE_FINISHED)
  {
    throw std::runtime_error("NAA call ended in state " + std::to_string(state) + " instead of finished");
  }
}

BaseNaa::BaseNaa(NaaAcceleratorAddress address, int nInputMRs, int nOutputMRs)
  : inPara_(nInputMRs)
  , outPara_(nOutputMRs)
  , naaAcceleratorAddress_(address)
{
  if (nInputMRs <= 0)
  {
    throw std::runtime_error("The number of input memory regions must be positive");
  }
  if (nOutputMRs != 1)
  {
    throw std::runtime_error("The number of output memory regions must be exactly one (limitation of NAA)");
  }
}

BaseNaa::~BaseNaa()
{
  if (initialized_)
  {
    naaice_disconnect_and_cleanup(naa_comm_ctx_);
    initialized_ = false;
  }
}

void BaseNaa::createHandle_()
{
  const std::string local_ip = NaaPool::GetInstance().getConfig().local_ip;

  std::vector<char *> mrAddresses;
  std::vector<size_t> mrSizes;
  for (unsigned int i = 0; i < inPara_.size(); i++)
  {
    mrAddresses.push_back(static_cast<char *>(inPara_[i].addr));
    mrSizes.push_back(inPara_[i].size);
  }

  for (unsigned int i = 0; i < outPara_.size(); i++)
  {
    bool is_duplicate = false;
    for (unsigned int j = 0; j < inPara_.size(); j++)
    {
      if (outPara_[i].addr == inPara_[j].addr)
      {
        is_duplicate = true;
        break;
      }
    }
    if (!is_duplicate)
    {
      mrAddresses.push_back(static_cast<char *>(outPara_[i].addr));
      mrSizes.push_back(outPara_[i].size);
    }
  }

  // Hosts sharing an accelerator alias each other unless each starts past the previous one's
  // footprint. A span of this context's own regions keeps DCT2 inside its 32 KiB of on-chip memory.
  constexpr uint64_t NAA_ADDRESS_PAGE = 4096;   // naaice's NAA_PAGE_WIDTH
  const char    *slotEnv    = std::getenv("NAA_HOST_SLOT");
  const uint64_t slot       = slotEnv != nullptr ? std::strtoull(slotEnv, nullptr, 10) : 0;
  uint64_t       span       = 0;
  for (const size_t size: mrSizes)
  {
    span += ((size + NAA_ADDRESS_PAGE - 1) / NAA_ADDRESS_PAGE) * NAA_ADDRESS_PAGE;
  }
  const uint64_t addrOffset = slot * span;
  if (slot != 0)
  {
    std::cout << " NAA capability " << capability_id_ << " host slot " << slot << " at accelerator offset 0x"
              << std::hex << addrOffset << std::dec << std::endl;
  }

  if (naaice_init_communication_context(&naa_comm_ctx_, addrOffset, mrSizes.data(), mrAddresses.data(),
                                        mrAddresses.size(), 0, 0,
                                        socket_id_, local_ip.c_str(), naaAcceleratorAddress_.ip.c_str(),
                                        SERVER_CONNECTION_PORT) != 0)
  {
    throw std::runtime_error("naaice_init_communication_context failed");
  }
  uint8_t imm_bytes[3] = { 0, 0, 0 };
  if (naaice_set_immediate(naa_comm_ctx_, imm_bytes))
  {
    throw std::runtime_error("naaice_set_immediate failed");
  }
  if (naaice_setup_connection(naa_comm_ctx_))
  {
    throw std::runtime_error("naaice_setup_connection failed");
  }

  // Set input and output memory regions.
  for (unsigned int i = 0; i < inPara_.size(); i++)
  {
    bool mrExists = false;
    for (int j = 0; j < naa_comm_ctx_->no_local_mrs; j++)
    {
      if (inPara_[i].addr == (void *)naa_comm_ctx_->mr_local_data[j].addr)
      {
        mrExists = true;
        if (inPara_[i].single_send == true)
        {
          if (naaice_set_singlesend_mr(naa_comm_ctx_, j))
          {
            throw std::runtime_error("naaice_set_singlesend_mr failed");
          };
        }
        if (naaice_set_input_mr(naa_comm_ctx_, j))
        {
          throw std::runtime_error("naaice_set_input_mr failed");
        }
        break;
      }
    }
    if (!mrExists)
    {
      throw std::runtime_error("Requested input parameter which was not previously passed to "
                               "naaice_init_communication_context.");
    }
  }

  for (unsigned int i = 0; i < outPara_.size(); i++)
  {
    bool param_exists = false;
    for (int j = 0; j < naa_comm_ctx_->no_local_mrs; j++)
    {
      if (outPara_[i].addr == (void *)naa_comm_ctx_->mr_local_data[j].addr)
      {
        param_exists = true;
        if (naaice_set_output_mr(naa_comm_ctx_, j))
        {
          throw std::runtime_error("naaice_set_output_mr failed");
        }
        break;
      }
    }
    if (!param_exists)
    {
      throw std::runtime_error("Requested output parameter which was not previously passed to "
                               "naaice_init_communication_context.");
    }
  }

  if (naaice_register_mrs(naa_comm_ctx_))
  {
    throw std::runtime_error("naaice_register_mrs failed");
  }
  if (naaice_do_mrsp(naa_comm_ctx_))
  {
    throw std::runtime_error("naaice_do_mrsp failed");
  }
}

void BaseNaa::init()
{
  if (!initialized_)
  {
    initParams_();
    createHandle_();
    initialized_ = true;
    immediateRecords_.reserve(EXPECTED_ITERATION_NUM);
  }
}

void BaseNaa::invoke()
{
  if (!initialized_)
  {
    // TODO: initialize if not already initialized?
    throw std::runtime_error("NAA not initialized");
  }
#ifdef NAA_ENABLE_RPC_TIMING
  invokeStartTime_ = std::chrono::steady_clock::now();
#endif
  if (naaice_init_data_transfer(naa_comm_ctx_))
  {
    throw std::runtime_error("naaice_init_data_transfer failed");
  }
  pendingInvokeImmediate_ = { 0, 0, 0 };
}

void BaseNaa::invoke(uint8_t immediateBytes[3], std::vector<uint32_t> &byteSizesSent)
{
  if (!initialized_)
  {
    throw std::runtime_error("NAA not initialized");
  }
  if (static_cast<int>(byteSizesSent.size()) != static_cast<int>(inPara_.size()))
  {
    throw std::runtime_error("byteSizesSent size mismatch with number of input parameters");
  }
#ifdef NAA_ENABLE_RPC_TIMING
  invokeStartTime_ = std::chrono::steady_clock::now();
#endif
  if (naaice_set_immediate(naa_comm_ctx_, immediateBytes))
  {
    throw std::runtime_error("naaice_set_immediate failed");
  }
  for (unsigned int i = 0; i < byteSizesSent.size(); i++)
  {
    if (naaice_set_bytes_to_send(naa_comm_ctx_, i, byteSizesSent[i]))
    {
      throw std::runtime_error("naaice_set_bytes_to_send failed");
    }
  }
  if (naaice_init_data_transfer(naa_comm_ctx_))
  {
    throw std::runtime_error("naaice_init_data_transfer failed");
  }
  pendingInvokeImmediate_ = { immediateBytes[0], immediateBytes[1], immediateBytes[2] };
}

// TODO: non-blocking
naa_status BaseNaa::wait()
{
  if (!initialized_)
  {
    throw std::runtime_error("Naa not initialized");
  }
  naa_status stat;
  // One wakeup drains whatever the queue holds, which need not yet include the response.
  while (naa_comm_ctx_->state < NAAICE_FINISHED)
  {
    if (naaice_poll_cq_blocking(naa_comm_ctx_))
    {
      throw std::runtime_error("naa_wait failed");
    }
  }
  throwUnlessFinished(naa_comm_ctx_->state);
  double rpcTimeNs = 0.0;
#ifdef NAA_ENABLE_RPC_TIMING
  rpcTimeNs = std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - invokeStartTime_).count();
#endif
  const double hwTimeNs =
    clockRateHz_ > 0.0 ? static_cast<double>(naa_comm_ctx_->response_user_immediate) / clockRateHz_ * 1e9 : 0.0;
  immediateRecords_.emplace_back(pendingInvokeImmediate_, naa_comm_ctx_->response_user_immediate, rpcTimeNs, hwTimeNs);
  stat.state          = naa_comm_ctx_->state;
  stat.user_immediate = naa_comm_ctx_->response_user_immediate;
  stat.bytes_received = naa_comm_ctx_->bytes_received;
  return stat;
}

// busy waiting for faster completion but with more CPU overhead
naa_status BaseNaa::busyWait()
{
  if (!initialized_)
  {
    throw std::runtime_error("Naa not initialized");
  }
  naa_status stat;
  if (naaice_poll_cq_busy(naa_comm_ctx_))
  {
    throw std::runtime_error(std::string("poll cq nonblocking for naa_comm_ctx error"));
  }
  throwUnlessFinished(naa_comm_ctx_->state);
  double rpcTimeNs = 0.0;
#ifdef NAA_ENABLE_RPC_TIMING
  rpcTimeNs = std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - invokeStartTime_).count();
#endif
  const double hwTimeNs =
    clockRateHz_ > 0.0 ? static_cast<double>(naa_comm_ctx_->response_user_immediate) / clockRateHz_ * 1e9 : 0.0;
  immediateRecords_.emplace_back(pendingInvokeImmediate_, naa_comm_ctx_->response_user_immediate, rpcTimeNs, hwTimeNs);
  stat.state          = naa_comm_ctx_->state;
  stat.user_immediate = naa_comm_ctx_->response_user_immediate;
  stat.bytes_received = naa_comm_ctx_->bytes_received;
  return stat;
}

naa_status BaseNaa::runWait()
{
  invoke();
  return wait();
}

naa_status BaseNaa::runWait(uint8_t immediateBytes[3], std::vector<uint32_t> &byteSizesSent)
{
  invoke(immediateBytes, byteSizesSent);
  return wait();
}

// Write response immediate (should be hardware cycle count)
void BaseNaa::writeKernelCycleCountsToFile(const std::string &filePath) const
{
  std::ofstream file(filePath);
  if (!file.is_open())
  {
    throw std::runtime_error("Could not open file for writing: " + filePath);
  }
  for (const auto &rec: immediateRecords_)
  {
    file << rec.response_immediate << "\n";
  }
}

// Packed records, host byte order; numpy dtype:
// [("invoke_immediate","u4"),("response_immediate","u4"),("rpc_time_ns","f4"),("hw_time_ns","f4")]
void BaseNaa::writeInvocationRecordsToFile(const std::string &filePath) const
{
  struct BinaryRecord
  {
    uint32_t invoke_immediate;
    uint32_t response_immediate;
    float    rpc_time_ns;
    float    hw_time_ns;
  };
  static_assert(sizeof(BinaryRecord) == 16, "BinaryRecord must not be padded");

  std::ofstream file(filePath, std::ios::binary);
  if (!file.is_open())
  {
    throw std::runtime_error("Could not open file for writing: " + filePath);
  }

  for (const auto &rec: immediateRecords_)
  {
    // 3 Bytes as 24-Bit Integer (Big-Endian)
    const BinaryRecord out { (static_cast<uint32_t>(rec.invoke_immediate[0]) << 16) |
                               (static_cast<uint32_t>(rec.invoke_immediate[1]) << 8) |
                               static_cast<uint32_t>(rec.invoke_immediate[2]),
                             rec.response_immediate, static_cast<float>(rec.rpc_time_ns),
                             static_cast<float>(rec.hw_time_ns) };
    file.write(reinterpret_cast<const char *>(&out), sizeof(out));
  }
}