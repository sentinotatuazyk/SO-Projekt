#pragma once
#include "ipc.hpp"
#include <string>

void loguj_zdarzenie(const IpcHandles& ipc, const char* rola, const char* typ_zdarzenia, const std::string& opis);
