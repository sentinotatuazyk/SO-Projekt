// src/common/logger.cpp
#include "logger.hpp"
#include <cstdio>
#include <unistd.h>
#include <fcntl.h>
#include <ctime>

void loguj_zdarzenie(const IpcHandles& ipc, const char* rola, const char* typ_zdarzenia, const std::string& opis) {
    if (ipc.sala == nullptr || ipc.sem_id == -1) return;
    int sem_log = ipc.sala->pojemnosc_calkowita + SEM_OFF_LOGGER;

    if (!sem_opusc(ipc.sem_id, sem_log)) return;

    time_t now = time(nullptr);
    struct tm tm_info{};
    localtime_r(&now, &tm_info);
    char czas_buf[32];
    strftime(czas_buf, sizeof(czas_buf), "%H:%M:%S", &tm_info);

    // 1. Raport tekstowy wymagany przez prowadzącego (symulacja.log)
    FILE* f = std::fopen("symulacja.log", "a");
    if (f != nullptr) {
        std::fprintf(f, "[%s] [%s PID=%d] [%s] %s\n", czas_buf, rola, getpid(), typ_zdarzenia, opis.c_str());
        std::fclose(f);
    }

    // 2. Strumień JSON Lines (symulacja_events.jsonl) - przyszłe TUI w Rust (ratatui) może go czytać na żywo
    FILE* fj = std::fopen("symulacja_events.jsonl", "a");
    if (fj != nullptr) {
        std::fprintf(fj, "{\"ts\":\"%s\",\"pid\":%d,\"role\":\"%s\",\"event\":\"%s\",\"msg\":\"%s\",\"free\":%d,\"hall\":%d}\n",
                     czas_buf, getpid(), rola, typ_zdarzenia, opis.c_str(),
                     ipc.sala->wolne_miejsca, ipc.sala->osoby_na_sali);
        std::fclose(fj);
    }

    std::printf("[%s] [%s:%d] %s\n", czas_buf, rola, getpid(), opis.c_str());
    std::fflush(stdout);

    sem_podnies(ipc.sem_id, sem_log);
}
