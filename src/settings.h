// The settings --set takes.
#pragma once

#include "common.h"

namespace pogue {

// Takes NAME=VALUE; returns what is wrong with it, or nothing
std::string Set(const std::string& text);
const std::string& Get(const std::string& name);
// Whether it was given, or is as it always is
bool Given(const std::string& name);
bool On(const std::string& name);
int Number(const std::string& name);
int PrintSettings();

} // namespace pogue
