// Top of the mod detail panel: the mod's own armour / weapon / character models in 3D, when it has any.
#include "app_state.h"

#include <algorithm>
#include <imgui.h>

void release_preview()
{
    release_model_view();
    release_page_picture();
}

void shutdown_preview()
{
    shutdown_model_view();
    release_option_pictures();
    release_page_picture();
}

bool draw_preview(const mgr::ModEntry& m)
{
    if (mod_models(m).empty()) {
        return !mod_models_known(m); // still being looked for: a picture in their place would only flash up
    }
    const float w = ImGui::GetContentRegionAvail().x;
    // A widened panel must not push the model picker and "Karaktere ver" below its foot.
    draw_model_view(m, w, std::min(w * 0.75f, ImGui::GetContentRegionAvail().y * 0.65f));
    return true;
}
