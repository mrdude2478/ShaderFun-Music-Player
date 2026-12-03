#pragma once
// The station list (sdmc:/switch/shaderfun/radio.txt) as the app uses it: loaded once, saved at every change, and read again when the
// file is changed from outside (edited over FTP or on a computer). Main thread only.

#include <stdint.h>

#include <string>
#include <vector>

#include "radiostations.h"

namespace radiolist {

void init();                                              // loads the file (it does not have to exist)
void poll();                                              // every frame: notices a changed file (checks every few seconds)
const std::vector<radiostations::Station>& stations();
int count();
uint32_t version();                                       // goes up at every change, so pages know to redraw

bool add(const std::string& name, const std::string& url, std::string& error);
bool remove(int index);
bool rename(int index, const std::string& name, std::string& error);

std::string nameFor(const std::string& url);              // the name in the list, or the host name when it is not in the list

} // namespace radiolist
