#pragma once

// A Mods-panel dropdown whose rows are in another order than the values stored in its config
// var. The stored values are indices that saved configs already use, so new or renamed options
// cannot simply be sorted in; this maps between the two.

#include "mods/service.hpp"
#include "mods/svc/config.h"
#include "mods/svc/ui.h"

#include <cstddef>
#include <cstdint>

namespace dsc::panel {

struct OrderedDropdown {
    const ConfigVarHandle* var;
    const int64_t* values;  // the stored value of each row
    size_t count;
    int64_t defaultValue;

    int64_t stored() const {
        int64_t v = defaultValue;
        svc_config->get_int(mod_ctx, *var, &v);
        return v;
    }
    size_t row_of(int64_t value) const {
        for (size_t i = 0; i < count; ++i) {
            if (values[i] == value) {
                return i;
            }
        }
        return value == defaultValue ? 0 : row_of(defaultValue);
    }
    // Binds `desc` to this; it must outlive the panel (static storage).
    void bind(UiControlDesc& desc) const {
        desc.binding = UI_BINDING_CALLBACKS;
        desc.user_data = const_cast<OrderedDropdown*>(this);
        desc.get = [](ModContext*, void* self, UiControlValue* out) {
            const auto* d = static_cast<const OrderedDropdown*>(self);
            out->int_value = static_cast<int64_t>(d->row_of(d->stored()));
        };
        desc.set = [](ModContext*, void* self, const UiControlValue* value) {
            const auto* d = static_cast<const OrderedDropdown*>(self);
            if (value->int_value >= 0 && static_cast<size_t>(value->int_value) < d->count) {
                svc_config->set_int(mod_ctx, *d->var, d->values[value->int_value]);
            }
        };
        desc.is_modified = [](ModContext*, void* self) {
            const auto* d = static_cast<const OrderedDropdown*>(self);
            return d->stored() != d->defaultValue;
        };
    }
};

}  // namespace dsc::panel
