#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <memory>

#include "esphome.h"

namespace onx_device_type_select {

using SaveOption = void (*)(size_t slot, const char *option);
using IsConfigured = bool (*)(size_t slot);
using RefreshOptions = bool (*)(size_t slot, esphome::select::Select *select);

class DeviceTypeSelect : public esphome::select::Select {
 public:
  DeviceTypeSelect(size_t slot, SaveOption save_option) : slot_(slot), save_option_(save_option) {
    this->set_number(static_cast<unsigned>(slot + 21));
  }

  void set_number(unsigned number) {
    std::snprintf(this->name_, sizeof(this->name_), "%u. Device%u Config",
                  number, static_cast<unsigned>(this->slot_ + 1));
  }
  const char *name() const { return this->name_; }

  // Keep the original slot-based key while the visible number follows configured devices.
  uint32_t object_id_hash() const {
    char original_name[sizeof(this->name_)];
    std::snprintf(original_name, sizeof(original_name), "%u. Device%u Config",
                  static_cast<unsigned>(this->slot_ + 21), static_cast<unsigned>(this->slot_ + 1));
    uint32_t hash = 2166136261UL;
    for (const char *ch = original_name; *ch != '\0'; ++ch) {
      const char normalized = *ch == ' ' || *ch == '.' ? '_' :
                              (*ch >= 'A' && *ch <= 'Z' ? static_cast<char>(*ch - 'A' + 'a') : *ch);
      hash = (hash * 16777619UL) ^ static_cast<uint8_t>(normalized);
    }
    return hash;
  }

 protected:
  void control(size_t index) override {
    this->save_option_(this->slot_, this->option_at(index));
    this->publish_state(index);
  }

 private:
  size_t slot_;
  SaveOption save_option_;
  char name_[24]{};
};

template<size_t SlotCount> class DeviceTypeSelectManager {
 public:
  DeviceTypeSelectManager(IsConfigured is_configured, RefreshOptions refresh_options, SaveOption save_option)
      : is_configured_(is_configured), refresh_options_(refresh_options), save_option_(save_option) {}

  bool sync() {
    std::array<bool, SlotCount> desired{};
    size_t configured_count = 0;
    bool changed = false;
    for (size_t slot = 0; slot < SlotCount; ++slot) {
      desired[slot] = this->is_configured_(slot);
      configured_count += desired[slot];
      changed |= desired[slot] != this->registered_[slot];
    }
    if (!changed) {
      return false;
    }

    // ESPHome exposes a const view of its select registry. Rebuild it on the
    // main loop while keeping removed objects alive for in-flight API work.
    auto &selects = const_cast<esphome::StaticVector<esphome::select::Select *, ESPHOME_ENTITY_SELECT_COUNT> &>(
        esphome::App.get_selects());
    std::array<esphome::select::Select *, ESPHOME_ENTITY_SELECT_COUNT> retained{};
    size_t retained_count = 0;
    for (auto *select : selects) {
      if (!this->owns_(select)) {
        retained[retained_count++] = select;
      }
    }
    if (retained_count + configured_count > selects.capacity()) {
      ESP_LOGE("device_type_select", "insufficient ESPHome select capacity for Device Config entities");
      return false;
    }

    selects.clear();
    for (size_t i = 0; i < retained_count; ++i) {
      esphome::App.register_select(retained[i]);
    }
    unsigned next_number = 21;
    constexpr uint32_t config_flag = static_cast<uint32_t>(esphome::ENTITY_CATEGORY_CONFIG)
                                     << esphome::ENTITY_FIELD_ENTITY_CATEGORY_SHIFT;
    for (size_t slot = 0; slot < SlotCount; ++slot) {
      this->registered_[slot] = desired[slot];
      if (!desired[slot]) {
        continue;
      }
      if (this->selects_[slot] == nullptr) {
        this->selects_[slot] = std::make_unique<DeviceTypeSelect>(slot, this->save_option_);
      }
      auto *select = this->selects_[slot].get();
      select->set_number(next_number++);
      esphome::App.register_select(select, select->name(), select->object_id_hash(), config_flag);
    }
    return true;
  }

  bool refresh(size_t slot) {
    if (slot >= SlotCount || !this->registered_[slot]) {
      return false;
    }
    return this->refresh_options_(slot, this->selects_[slot].get());
  }

  void refresh_all() {
    for (size_t slot = 0; slot < SlotCount; ++slot) {
      this->refresh(slot);
    }
  }

 private:
  bool owns_(const esphome::select::Select *select) const {
    for (const auto &owned : this->selects_) {
      if (owned.get() == select) {
        return true;
      }
    }
    return false;
  }

  IsConfigured is_configured_;
  RefreshOptions refresh_options_;
  SaveOption save_option_;
  std::array<std::unique_ptr<DeviceTypeSelect>, SlotCount> selects_{};
  std::array<bool, SlotCount> registered_{};
};

}  // namespace onx_device_type_select
