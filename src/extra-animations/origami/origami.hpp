// SPDX-License-Identifier: MIT
#pragma once
#include <wayfire/plugins/animate/animate.hpp>

namespace wf::origami
{
class effects
{
    bool airplane = false;
    bool swan     = false;

  public:
    void init(animate::animate_effects_registry_t& registry);
    void fini(animate::animate_effects_registry_t& registry);
};
}
