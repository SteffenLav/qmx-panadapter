// The Activation window's "Spot me", "On air now" and "Places nearby" for the
// web page. Same lists, tune and post as the Tab5.
#pragma once
#include "cJSON.h"

// Actions "air_list", "places_list", "air_tune", "self_spot". Returns the reply
// (caller sends and deletes it), or NULL if the action is not one of these.
cJSON *web_activation_cmd(const char *action, const cJSON *root);
