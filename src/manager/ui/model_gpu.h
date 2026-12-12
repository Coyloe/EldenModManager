#pragma once
// D3D11 side of the 3D model view (model_gpu.cpp); the panel itself is model_view.cpp.
#include "manager/core/manager_core.h"
#include "manager/core/model_core.h"

struct ModelCamera {
    float yaw, pitch, zoom; // orbit around the model's centre; zoom 1 frames the whole model
    float pan_x, pan_y;     // focus offset, in model units
};

void model_gpu_warm();                        // compiles the shaders on a worker, so the first model opens without a pause
bool model_gpu_begin(unsigned w, unsigned h); // shaders + an on-screen target of that size; false when the GPU cannot
void model_gpu_upload(const mdl::Model& m);   // replaces the mesh on the GPU
float model_gpu_radius();                     // half the model's box diagonal
void* model_gpu_draw(const ModelCamera& cam); // draws into the on-screen target; its texture for ImGui::Image
void model_gpu_free_mesh();
void model_gpu_release(); // everything, before the device goes away
