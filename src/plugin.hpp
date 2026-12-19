#pragma once
#include <rack.hpp>


using namespace rack;

// Declare the Plugin, defined in plugin.cpp
extern Plugin* pluginInstance;

// Declare each Model, defined in each module source file
extern Model* modelCombverb;
extern Model* modelMatherizer;
extern Model* modelScrambler;
extern Model* modelUnscrambler;
extern Model* modelXenizer;
#ifndef METAMODULE
extern Model* modelXenScribe;
#endif
