#pragma once
#include "main.hpp"

constexpr int MAX_REZERWACJI = MAX_POJEMNOSC * 2;

void handler_kasa(int);
void obsluz_rezerwacje(const KasaKomunikat &req, KasaKomunikat &resp);
