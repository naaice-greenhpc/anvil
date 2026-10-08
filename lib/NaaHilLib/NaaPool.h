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

#include "NaaContext.h"
#include "NaaHilTypes.h"
#include "json.hpp"

#include <cstdlib>
#include <algorithm>
#include <functional>
#include <fstream>
#include <iostream>
#include <memory>
#include <mutex>
#include <optional>
#include <typeindex>
#include <unordered_map>

inline constexpr const char *NAA_CONFIG_KEY = "NAA_HIL_CONFIG";

struct NaaConfig
{
  std::string                        local_ip;
  std::vector<NaaAcceleratorAddress> addresses;
};

inline void from_json(const nlohmann::json &j, NaaAcceleratorAddress &c)
{
  j.at("ip").get_to(c.ip);
  j.at("capability_id").get_to(c.capability_id);

  // HwNaa: socket_id identifies the physical FPGA socket (must be > 0)
  // SwNaa: unlimited sockets – routing via fncode == socket_id,
  //        therefore socket_id must equal capability_id.
  //        Omit socket_id in config (or set to 0) to use capability_id as default.
  if (j.contains("socket_id") && j.at("socket_id").get<int>() > 0)
  {
    j.at("socket_id").get_to(c.socket_id);
  }
  else
  {
    c.socket_id = c.capability_id + 1;
  }

  j.at("accelerator_description").get_to(c.accelerator_description);
}

inline void from_json(const nlohmann::json &j, NaaConfig &c)
{
  j.at("local_ip").get_to(c.local_ip);
  j.at("addresses").get_to(c.addresses);
}

inline std::optional<NaaConfig> loadNaaConfig()
{
  const char *configValue = std::getenv(NAA_CONFIG_KEY);
  if (configValue == nullptr)
  {
    std::cout << "NAA config environment variable " << NAA_CONFIG_KEY << " is not set.\n";
    return std::nullopt;
  }

  std::string jsonString;
  if (configValue[0] == '{')   // inline JSON
  {
    jsonString = configValue;
  }
  else   // Dateipfad
  {
    std::ifstream file(configValue);
    if (!file.is_open())
    {
      std::cerr << "Could not open config file: " << configValue << "\n";
      return std::nullopt;
    }
    jsonString = std::string(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
  }

  try
  {
    return nlohmann::json::parse(jsonString).get<NaaConfig>();
  }
  catch (const nlohmann::detail::parse_error &e)
  {
    std::cerr << "Config parse error: " << e.what() << "\n";
    return std::nullopt;
  }
}

struct AcceleratorKey
{
  std::type_index       type;
  NaaAcceleratorAddress address;

  bool operator==(const AcceleratorKey &other) const { return type == other.type && address == other.address; }
};

struct AcceleratorKeyHash
{
  std::size_t operator()(const AcceleratorKey &key) const
  {
    std::size_t h1 = std::hash<std::type_index> {}(key.type);
    std::size_t h2 = std::hash<std::string> {}(key.address.ip);
    std::size_t h3 = std::hash<int> {}(key.address.socket_id);
    return h1 ^ (h2 << 1) ^ (h3 << 2);
  }
};

class NaaPool;

// Registry for local test implementations
class TestImplementationRegistry
{
public:
  using RegisterFunc = std::function<void(NaaPool &)>;

  static TestImplementationRegistry &instance()
  {
    static TestImplementationRegistry reg;
    return reg;
  }

  // Called by static TestImplementationRegistrar objects
  void add(RegisterFunc func) { registerers_.push_back(std::move(func)); }

  // Called once by the NaaPool constructor
  void registerAllAt(NaaPool &pool)
  {
    for (auto &func: registerers_)
    {
      func(pool);
    }
  }

private:
  TestImplementationRegistry() = default;
  std::vector<RegisterFunc> registerers_;
};

// Helper for static auto-registration
struct TestImplementationRegistrar
{
  explicit TestImplementationRegistrar(TestImplementationRegistry::RegisterFunc func)
  { TestImplementationRegistry::instance().add(std::move(func)); }
};

class NaaPool
{

public:
  NaaPool(const NaaPool &)            = delete;
  NaaPool &operator=(const NaaPool &) = delete;
  NaaPool(NaaPool &&)                 = delete;
  NaaPool &operator=(NaaPool &&)      = delete;

  static NaaPool &GetInstance()
  {
    static NaaPool instance;
    return instance;
  }

  // factory registration for test implementations
  template<typename TInterface, typename TTestImpl> void registerTestImplementation()
  {
    static_assert(std::is_base_of_v<INaa, TInterface>, "TInterface must derive from INaa");
    static_assert(std::is_base_of_v<INaa, TTestImpl>, "TTestImpl must derive from INaa");

    std::lock_guard<std::mutex> lock(configsMutex_);
    testFactories_[std::type_index(typeid(TInterface))] = []() -> std::unique_ptr<INaa>
    { return std::make_unique<TTestImpl>(); };
  }

  template<typename T> T *acquireAccelerator()
  {
    static_assert(std::is_base_of_v<INaa, T>, "T must derive from INaa");
    switch (getNaaMode<T>())
    {
    case NAA_HIL_ENABLED:
      return acquireHardwareAccelerator_<T>();

    case NAA_HIL_TEST:
      return acquireTestAccelerator_<T>();

    case NAA_HIL_DISABLED:
    default:
      return nullptr;
    }
  }

  template<typename T> void releaseAccelerator(T *accelerator)
  {
    static_assert(std::is_base_of_v<INaa, T>, "T must derive from INaa");
    if (accelerator == nullptr)
    {
      return;
    }

    std::lock_guard<std::mutex> lock(configsMutex_);
    AcceleratorKey              key { std::type_index(typeid(T)), accelerator->getAddress() };
    auto                        it = accelerators_.find(key);

    if (it != accelerators_.end() && it->second.get() == accelerator)
    {
      if (naaMode_ == NAA_HIL_ENABLED)
      {
        releaseNaaAddressUnsafe_(accelerator->getAddress());
      }
      accelerators_.erase(it);
    }
  }

  void releaseNaaAddress(const NaaAcceleratorAddress &address)
  {
    std::lock_guard<std::mutex> lock(configsMutex_);
    releaseNaaAddressUnsafe_(address);
  }

  // Count all active accelerators of a type
  template<typename T> int countAcceleratorsOfType() const
  {
    std::lock_guard<std::mutex> lock(configsMutex_);
    auto                        targetType = std::type_index(typeid(T));

    return std::count_if(accelerators_.begin(), accelerators_.end(),
                         [&targetType](const auto &entry) { return entry.first.type == targetType; });
  }

  // Count all used accelerators
  int inUse() const
  {
    std::lock_guard<std::mutex> lock(configsMutex_);
    return std::count(std::begin(naaAccInUse_), std::end(naaAccInUse_), true);
  };

  void reset()
  {
    std::lock_guard<std::mutex> lock(configsMutex_);
    accelerators_.clear();
    std::fill(naaAccInUse_.begin(), naaAccInUse_.end(), false);
  }

  void setNaaMode(NaaHilMode mode)
  {
    std::lock_guard<std::mutex> lock(configsMutex_);
    naaMode_ = mode;
    if (mode == NAA_HIL_ENABLED)
    {
      loadConfig_();
    }
  }

  template<typename T> void setNaaMode(NaaHilMode mode)
  {
    std::lock_guard<std::mutex> lock(configsMutex_);
    capabilityModes_[std::type_index(typeid(T))] = mode;
    if (mode == NAA_HIL_ENABLED)
    {
      loadConfig_();
    }
  }

  NaaHilMode getNaaMode() const
  {
    std::lock_guard<std::mutex> lock(configsMutex_);
    return naaMode_;
  }

  template<typename T> NaaHilMode getNaaMode() const
  {
    std::lock_guard<std::mutex> lock(configsMutex_);
    // Per-capability settings take precedence over global settings
    NaaHilMode                  mode = naaMode_;
    auto                        it   = capabilityModes_.find(std::type_index(typeid(T)));
    if (it != capabilityModes_.end())
    {
      mode = it->second;
    }
    return mode;
  }

  NaaConfig getConfig() const
  {
    std::lock_guard<std::mutex> lock(configsMutex_);
    return config_;
  }

private:
  NaaPool()
  {
    // ulog defaults to trace, and naaice traces every rpc.
    ulog_output_level_set_all(ULOG_LEVEL_ERROR);
    //  Auto-register all statically registered test implementations
    TestImplementationRegistry::instance().registerAllAt(*this);
  };

  void loadConfig_()
  {
    auto cfg = loadNaaConfig();
    if (!cfg)
    {
      std::cout << "Abort NAA pool creation for now.\n";
      return;
    }
    config_ = std::move(*cfg);
    naaAccInUse_.resize(config_.addresses.size(), false);
  }

  template<typename T> T *acquireHardwareAccelerator_()
  {
    std::lock_guard<std::mutex> lock(configsMutex_);

    // Get new NAA address (throws an exception if none is available)
    auto naaAddress = acquireNaaAddress_(T::CAPABILITY_ID);

    try
    {
      auto accelerator = std::make_unique<T>(naaAddress);
      T   *ptr         = accelerator.get();

      AcceleratorKey key { std::type_index(typeid(T)), naaAddress };
      accelerators_[key] = std::move(accelerator);
      return ptr;
    }
    catch (...)
    {
      releaseNaaAddress(naaAddress);
      throw;
    }
  }

  template<typename T> T *acquireTestAccelerator_()
  {
    std::lock_guard<std::mutex> lock(configsMutex_);

    auto factoryIt = testFactories_.find(std::type_index(typeid(T)));
    if (factoryIt == testFactories_.end())
    {
      std::string msg = typeid(T).name();
      ulog_error(
        "Local accelerator test for %s is not registered. Fallback to mode NAA_HIL_DISABLED for this accelerator.",
        msg.c_str());
      return nullptr;
    }

    auto accelerator = factoryIt->second();
    T   *ptr         = static_cast<T *>(accelerator.get());

    // Dummy address for test accelerator
    static int     testCounter = 0;
    AcceleratorKey key { std::type_index(typeid(T)),
                         NaaAcceleratorAddress { "test", testCounter++, T::CAPABILITY_ID } };

    accelerators_[key] = std::move(accelerator);
    return ptr;
  }

  NaaAcceleratorAddress acquireNaaAddress_(int capability_id)
  {
    for (size_t i = 0; i < config_.addresses.size(); ++i)
    {
      if (config_.addresses[i].capability_id == capability_id && !naaAccInUse_[i])
      {
        naaAccInUse_[i] = true;
        return config_.addresses[i];
      }
    }
    throw std::runtime_error("No NAA accelerator available for capability ID " + std::to_string(capability_id));
  }

  void releaseNaaAddressUnsafe_(const NaaAcceleratorAddress &address)
  {
    for (size_t i = 0; i < config_.addresses.size(); ++i)
    {
      if (config_.addresses[i] == address)
      {
        naaAccInUse_[i] = false;
        return;
      }
    }
  }

  // global HIL mode as fallback
  NaaHilMode                                                                    naaMode_ = NAA_HIL_DISABLED;
  // HIL mode for each capability
  std::unordered_map<std::type_index, NaaHilMode>                               capabilityModes_;
  mutable std::mutex                                                            configsMutex_;
  std::vector<bool>                                                             naaAccInUse_ {};
  std::unordered_map<AcceleratorKey, std::unique_ptr<INaa>, AcceleratorKeyHash> accelerators_;
  std::unordered_map<std::type_index, std::function<std::unique_ptr<INaa>()>>   testFactories_;
  NaaConfig                                                                     config_;
};

// RAII-Guard class
template<typename T> class NaaAcceleratorGuard
{
  static_assert(std::is_base_of_v<INaa, T>, "T must derive from INaa");

public:
  NaaAcceleratorGuard() = default;
  ~NaaAcceleratorGuard() { release(); }

  NaaAcceleratorGuard(const NaaAcceleratorGuard &)            = delete;
  NaaAcceleratorGuard &operator=(const NaaAcceleratorGuard &) = delete;
  NaaAcceleratorGuard(NaaAcceleratorGuard &&)                 = delete;
  NaaAcceleratorGuard &operator=(NaaAcceleratorGuard &&)      = delete;

  void acquire()
  {
    if (ptr_ == nullptr)
    {
      ptr_ = NaaPool::GetInstance().acquireAccelerator<T>();
    }
  }

  void release()
  {
    if (ptr_ != nullptr)
    {
      NaaPool::GetInstance().releaseAccelerator(ptr_);
      ptr_ = nullptr;
    }
  }

  T       *operator->() { return ptr_; }
  const T *operator->() const { return ptr_; }
  T       *get() { return ptr_; }
  bool     isValid() const { return ptr_ != nullptr; }

  explicit operator bool() const { return ptr_ != nullptr; }

  bool operator==(std::nullptr_t) const { return ptr_ == nullptr; }
  bool operator!=(std::nullptr_t) const { return ptr_ != nullptr; }

private:
  T *ptr_ = nullptr;
};
