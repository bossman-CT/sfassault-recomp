// Widescreen culling (wide_cull.cpp): what the other users of the second pass need from it.
#pragma once
#include <cstdint>

namespace wide_cull {

// Before it draws a model, a draw callback asks fn_80068C7C for the model's share of its draw
// range, and that function first tests the model's sphere against a view cone: the camera's
// half-angle, as its sine and cosine at camera +148 and +152, and a ratio at +32 that gives the
// cone's height. The cone is the game's 4:3 view, so at 16:9 a model that lies wholly in a
// strip widescreen adds gets "not in view" and is not drawn at all, joints or not (issue #149).
//
// The camera's cone, saved while widen_view's wide cone is in its place.
struct SavedView {
    uint32_t camera = 0;
    uint32_t words[3] = {};
};
// Whether a view test should be widened now: widescreen, the switch on, a perspective view.
bool share_view_wide();
// Writes the wide frame's cone over the camera's (wider by the factor gcn-recomp widens the
// frame by; its height kept), saving the camera's own in `saved`. False, writing nothing, when
// there is no camera or no cone to widen. restore_view puts it back; between the two, only
// code whose memory writes are thrown away may run (a shadow evaluation, the second pass).
bool widen_view(SavedView* saved);
void restore_view(const SavedView& saved);

}  // namespace wide_cull
