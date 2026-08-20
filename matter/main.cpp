#include <app-common/zap-generated/attributes/Accessors.h>
#include <app-common/zap-generated/callback.h>
#include <app-common/zap-generated/ids/Attributes.h>
#include <app-common/zap-generated/ids/Clusters.h>
#include <app/clusters/identify-server/identify-server.h>
#include <app/clusters/thermostat-server/thermostat-server.h>
#include <lib/core/DataModelTypes.h>
#include <platform/CHIPDeviceLayer.h>

#include <atomic>
#include <cstdlib>
#include <cstring>
#include <memory>

#include "AppMain.h"
#include "madoka/matter_bridge.hpp"
#include "thermostat-delegate-impl.h"

using namespace chip;
using namespace chip::app;
using namespace chip::app::Clusters;

namespace {
constexpr EndpointId kThermostatEndpoint = 1;
std::unique_ptr<madoka::matter::MatterBridge> gBridge;
std::atomic_bool gApplyingBridgeState{false};

template <typename Setter>
void set_bridge_attribute(const char* name, Setter&& setter) {
  const auto status = setter();
  if (status != Protocols::InteractionModel::Status::Success) {
    ChipLogError(Zcl, "Failed to update Matter %s attribute: %u", name,
                 static_cast<unsigned>(status));
  }
}

void apply_bridge_state(intptr_t context) {
  std::unique_ptr<madoka::matter::ThermostatState> state(
      reinterpret_cast<madoka::matter::ThermostatState*>(context));
  gApplyingBridgeState = true;
  if (state->indoor_centi_celsius) {
    set_bridge_attribute("local temperature", [&] {
      return Thermostat::Attributes::LocalTemperature::Set(kThermostatEndpoint,
                                                           *state->indoor_centi_celsius);
    });
  }
  if (state->target_centi_celsius) {
    set_bridge_attribute("occupied cooling setpoint", [&] {
      return Thermostat::Attributes::OccupiedCoolingSetpoint::Set(kThermostatEndpoint,
                                                                  *state->target_centi_celsius);
    });
    set_bridge_attribute("occupied heating setpoint", [&] {
      return Thermostat::Attributes::OccupiedHeatingSetpoint::Set(kThermostatEndpoint,
                                                                  *state->target_centi_celsius);
    });
  }
  if (state->mode) {
    set_bridge_attribute("system mode", [&] {
      return Thermostat::Attributes::SystemMode::Set(
          kThermostatEndpoint,
          static_cast<Thermostat::SystemModeEnum>(static_cast<uint8_t>(*state->mode)));
    });
  }
  gApplyingBridgeState = false;
}

void bridge_status(const madoka::matter::ThermostatState& state) {
  auto copy = std::make_unique<madoka::matter::ThermostatState>(state);
  if (DeviceLayer::PlatformMgr().ScheduleWork(
          apply_bridge_state, reinterpret_cast<intptr_t>(copy.get())) == CHIP_NO_ERROR) {
    copy.release();
  }
}

void identify_start(::Identify*) {
  ChipLogProgress(Zcl, "Madoka identify started");
}
void identify_stop(::Identify*) {
  ChipLogProgress(Zcl, "Madoka identify stopped");
}
void trigger_effect(::Identify*) {}

::Identify gIdentify = {kThermostatEndpoint, identify_start, identify_stop,
                        Clusters::Identify::IdentifyTypeEnum::kVisibleIndicator, trigger_effect};
}  // namespace

void ApplicationInit() {
  gBridge = std::make_unique<madoka::matter::MatterBridge>(bridge_status);
  gBridge->start();
}

void ApplicationShutdown() {
  if (gBridge) {
    gBridge->stop();
    gBridge.reset();
  }
}

int main(int argc, char* argv[]) {
  VerifyOrDie(ChipLinuxAppInit(argc, argv) == 0);
  ChipLinuxAppMainLoop();
  std::_Exit(0);
}

void MatterPostAttributeChangeCallback(const ConcreteAttributePath& path, uint8_t, uint16_t size,
                                       uint8_t* value) {
  if (gApplyingBridgeState || !gBridge || path.mEndpointId != kThermostatEndpoint ||
      path.mClusterId != Thermostat::Id) {
    return;
  }
  if (path.mAttributeId == Thermostat::Attributes::SystemMode::Id && size == 1) {
    gBridge->set_mode(static_cast<madoka::matter::SystemMode>(*value));
  } else if ((path.mAttributeId == Thermostat::Attributes::OccupiedCoolingSetpoint::Id ||
              path.mAttributeId == Thermostat::Attributes::OccupiedHeatingSetpoint::Id) &&
             size == sizeof(int16_t)) {
    int16_t temperature = 0;
    memcpy(&temperature, value, sizeof(temperature));
    gBridge->set_target_temperature(temperature);
  }
}

void emberAfThermostatClusterInitCallback(EndpointId endpoint) {
  Thermostat::SetDefaultDelegate(endpoint, &Thermostat::ThermostatDelegate::GetInstance());
  set_bridge_attribute("minimum setpoint deadband", [&] {
    return Thermostat::Attributes::MinSetpointDeadBand::Set(endpoint, 0);
  });
}
