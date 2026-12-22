#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>

#include "esphome.h"
#include "esphome/core/preferences.h"

namespace onx_cover_config {

inline void save_mode(size_t index);
inline void save_step(size_t index);
inline void save_timeout(float value);

class ConfigSelect : public esphome::select::Select {
 public:
  explicit ConfigSelect(bool mode) : mode_(mode) {}

  void set_number(unsigned number) {
    std::snprintf(this->name_, sizeof(this->name_), "%u. [Cover] %s", number,
                  this->mode_ ? "Control Mode" : "Position Step");
  }
  const char *name() const { return this->name_; }

 protected:
  void control(size_t index) override {
    if (this->mode_) {
      save_mode(index);
    } else {
      save_step(index);
    }
    this->publish_state(index);
  }

 private:
  bool mode_;
  char name_[40]{};
};

class TimeoutNumber : public esphome::number::Number {
 public:
  TimeoutNumber() {
    this->traits.set_min_value(1);
    this->traits.set_max_value(10);
    this->traits.set_step(1);
  }

  void set_number(unsigned number) {
    std::snprintf(this->name_, sizeof(this->name_), "%u. [Cover] Operation Timeout (s)", number);
  }
  const char *name() const { return this->name_; }

 protected:
  void control(float value) override {
    save_timeout(value);
    this->publish_state(std::round(std::clamp(value, 1.0f, 10.0f)));
  }

 private:
  char name_[52]{};
};

struct Settings {
  uint32_t magic{0x434F5645};
  uint8_t mode{0};
  uint8_t step{1};
  uint8_t timeout{3};
  uint8_t reserved{0};
};

class Manager {
 public:
  void load() {
    if (this->loaded_ || esphome::global_preferences == nullptr) return;
    this->pref_ = esphome::global_preferences->make_preference<Settings>(0x434F5631);
    Settings stored{};
    if (this->pref_.load(&stored) && stored.magic == Settings{}.magic) {
      this->settings_ = stored;
      this->settings_.mode = std::min<uint8_t>(this->settings_.mode, 1);
      this->settings_.step = std::min<uint8_t>(this->settings_.step, 3);
      this->settings_.timeout = static_cast<uint8_t>(std::clamp<int>(this->settings_.timeout, 1, 10));
    }
    this->loaded_ = true;
  }

  bool sync(bool should_exist, unsigned first_number, bool reorder = false) {
    this->load();
    if (!should_exist && !this->registered_) return false;
    if (should_exist && this->registered_ && first_number == this->first_number_ && !reorder) return false;

    auto &selects = const_cast<esphome::StaticVector<esphome::select::Select *, ESPHOME_ENTITY_SELECT_COUNT> &>(
        esphome::App.get_selects());
    auto &numbers = const_cast<esphome::StaticVector<esphome::number::Number *, ESPHOME_ENTITY_NUMBER_COUNT> &>(
        esphome::App.get_numbers());
    std::array<esphome::select::Select *, ESPHOME_ENTITY_SELECT_COUNT> retained_selects{};
    std::array<esphome::number::Number *, ESPHOME_ENTITY_NUMBER_COUNT> retained_numbers{};
    size_t select_count = 0;
    size_t number_count = 0;
    for (auto *select : selects) {
      if (select != &this->mode_ && select != &this->step_)
        retained_selects[select_count++] = select;
    }
    for (auto *number : numbers) {
      if (number != &this->timeout_) retained_numbers[number_count++] = number;
    }
    if (should_exist && (select_count + 2 > selects.capacity() || number_count + 1 > numbers.capacity())) {
      ESP_LOGE("cover_config", "insufficient ESPHome entity capacity for Cover settings");
      return false;
    }

    selects.clear();
    for (size_t i = 0; i < select_count; ++i) esphome::App.register_select(retained_selects[i]);
    numbers.clear();
    for (size_t i = 0; i < number_count; ++i) esphome::App.register_number(retained_numbers[i]);
    this->registered_ = should_exist;
    this->first_number_ = first_number;
    if (!should_exist) return true;

    this->mode_.set_number(first_number);
    this->step_.set_number(first_number + 1);
    this->timeout_.set_number(first_number + 2);
    esphome::FixedVector<const char *> mode_options;
    mode_options.init(2);
    mode_options.push_back("Manual Confirm");
    mode_options.push_back("Delayed Apply");
    this->mode_.traits.set_options(mode_options);
    esphome::FixedVector<const char *> step_options;
    step_options.init(4);
    step_options.push_back("1%");
    step_options.push_back("5%");
    step_options.push_back("10%");
    step_options.push_back("25%");
    this->step_.traits.set_options(step_options);
    constexpr uint32_t config_flag = static_cast<uint32_t>(esphome::ENTITY_CATEGORY_CONFIG)
                                     << esphome::ENTITY_FIELD_ENTITY_CATEGORY_SHIFT;
    esphome::App.register_select(&this->mode_, this->mode_.name(), 0x434F564D,
                                 config_flag | (static_cast<uint32_t>(ONX_COVER_MODE_ICON_INDEX)
                                                << esphome::ENTITY_FIELD_ICON_SHIFT));
    esphome::App.register_select(&this->step_, this->step_.name(), 0x434F5653,
                                 config_flag | (static_cast<uint32_t>(ONX_COVER_STEP_ICON_INDEX)
                                                << esphome::ENTITY_FIELD_ICON_SHIFT));
    esphome::App.register_number(&this->timeout_, this->timeout_.name(), 0x434F5654,
                                 config_flag | (static_cast<uint32_t>(ONX_COVER_TIMEOUT_ICON_INDEX)
                                                << esphome::ENTITY_FIELD_ICON_SHIFT));
    this->mode_.publish_state(this->settings_.mode);
    this->step_.publish_state(this->settings_.step);
    this->timeout_.publish_state(this->settings_.timeout);
    return true;
  }

  bool manual() { this->load(); return this->settings_.mode == 0; }
  int position_step() {
    this->load();
    static constexpr int steps[] = {1, 5, 10, 25};
    return steps[this->settings_.step];
  }
  uint32_t timeout_ms() { this->load(); return static_cast<uint32_t>(this->settings_.timeout) * 1000u; }

  void set_mode(size_t index) { this->load(); this->settings_.mode = std::min<size_t>(index, 1); this->persist_(); }
  void set_step(size_t index) { this->load(); this->settings_.step = std::min<size_t>(index, 3); this->persist_(); }
  void set_timeout(float value) {
    this->load();
    this->settings_.timeout = static_cast<uint8_t>(std::round(std::clamp(value, 1.0f, 10.0f)));
    this->persist_();
  }

 private:
  void persist_() { if (this->loaded_) this->pref_.save(&this->settings_); }
  Settings settings_{};
  esphome::ESPPreferenceObject pref_{};
  ConfigSelect mode_{true};
  ConfigSelect step_{false};
  TimeoutNumber timeout_{};
  bool loaded_{false};
  bool registered_{false};
  unsigned first_number_{0};
};

inline Manager &manager() {
  static Manager instance;
  return instance;
}
inline void save_mode(size_t index) { manager().set_mode(index); }
inline void save_step(size_t index) { manager().set_step(index); }
inline void save_timeout(float value) { manager().set_timeout(value); }

}  // namespace onx_cover_config
