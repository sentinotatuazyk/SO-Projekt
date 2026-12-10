#include "common/config.hpp"
#include "common/ipc.hpp"
#include "common/logger.hpp"
#include <cerrno>
#include <csignal>
#include <ctime>
#include <cstdio>
#include <string>
#include <sys/msg.h>

static volatile sig_atomic_t g_koniec = 0;

void handler_kasa(int) {
    g_koniec = 1;
}

static const std::string optostring(OperacjaKasy input) {
    switch (input) {
        case OP_REZERWACJA: return "REZERWACJA";
        case OP_OPLATA:     return "OPLATA";
        case OP_ZWROT:      return "ZWROT";
        default:            return "Nieznane";
    }
}


void obsluz_rezerwacje(IpcHandles& ipc, const KasaKomunikat& req, KasaKomunikat& resp) {
    resp.mtype = req.pid_klienta;
    resp.pid_klienta = req.pid_klienta;
    resp.operacja = req.operacja;
    resp.preferencja = req.preferencja;
    resp.idx_miejsca = -1;
    resp.oplacone = req.oplacone;
    resp.sukces = false;
    resp.kwota = 0.0;

    if (!ipc.sala->kasa_otwarta || ipc.sala->ewakuacja) {
        return;
    }

    const int pojemnosc = ipc.sala->pojemnosc_calkowita;
    const int sem_stan = pojemnosc + SEM_OFF_STAN_SALI;

    switch (req.operacja) {
        case OP_REZERWACJA: {
            // Po 3 gongu drzwi sali są zamknięte, kasa nie sprzedaje już biletów
            if (ipc.sala->etap >= ETAP_GONG_3) break;

            for (int i = 0; i < pojemnosc; ++i) {
                // Wstępne filtrowanie po strefie (nie zmienia się w trakcie symulacji)
                if (req.preferencja != BRAK && ipc.sala->miejsca[i].typ != req.preferencja) continue;

                // Blokujemy TYLKO ten jeden konkretny fotel
                if (!sem_opusc(ipc.sem_id, i)) break;

                Miejsce& m = ipc.sala->miejsca[i];
                if (m.status == MIEJSCE_WOLNE) {
                    m.pid_klienta = req.pid_klienta;
                    m.status = req.oplacone ? MIEJSCE_SPRZEDANE : MIEJSCE_ZAREZERWOWANE;
                    m.czas_rezerwacji = req.oplacone ? 0 : std::time(nullptr);

                    if (sem_opusc(ipc.sem_id, sem_stan)) {
                        ipc.sala->wolne_miejsca--;
                        sem_podnies(ipc.sem_id, sem_stan);
                    }

                    resp.idx_miejsca = i;
                    resp.sukces = true;
                    resp.kwota = req.oplacone ? CENA_BAZOWA_BILETU : 0.0;

                    sem_podnies(ipc.sem_id, i);
                    break;
                }

                sem_podnies(ipc.sem_id, i);
            }
            break;
        }

        case OP_OPLATA: {
            int idx = req.idx_miejsca;
            if (idx < 0 || idx >= pojemnosc) break;

            if (!sem_opusc(ipc.sem_id, idx)) break;

            Miejsce& m = ipc.sala->miejsca[idx];
            // Opłacić można tylko aktywną rezerwację należącą do tego klienta
            if (m.status == MIEJSCE_ZAREZERWOWANE && m.pid_klienta == req.pid_klienta) {
                m.status = MIEJSCE_SPRZEDANE;
                m.czas_rezerwacji = 0; // Nie podlega już wygaszeniu przez timeout Ti

                resp.idx_miejsca = idx;
                resp.oplacone = true;
                resp.sukces = true;
                resp.kwota = CENA_BAZOWA_BILETU;
            }

            sem_podnies(ipc.sem_id, idx);
            break;
        }

        case OP_ZWROT: {
            int idx = req.idx_miejsca;
            if (idx < 0 || idx >= pojemnosc) break;

            // Zwrot w kasie możliwy wyłącznie >24h przed koncertem (ETAP_PRZEDSPRZEDAZ)
            if (ipc.sala->etap != ETAP_PRZEDSPRZEDAZ) break;

            if (!sem_opusc(ipc.sem_id, idx)) break;

            Miejsce& m = ipc.sala->miejsca[idx];
            if (m.status == MIEJSCE_SPRZEDANE && m.pid_klienta == req.pid_klienta) {
                m.status = MIEJSCE_WOLNE;
                m.pid_klienta = 0;
                m.czas_rezerwacji = 0;

                if (sem_opusc(ipc.sem_id, sem_stan)) {
                    ipc.sala->wolne_miejsca++;
                    sem_podnies(ipc.sem_id, sem_stan);
                }

                resp.idx_miejsca = idx; // Zwracamy klientowi info, który fotel zwrócono
                resp.sukces = true;
                resp.kwota = CENA_BAZOWA_BILETU * 0.9; // Zwrot pomniejszony o 10% prowizji
            }

            sem_podnies(ipc.sem_id, idx);
            break;
        }
    }
}

int main(){
    IpcHandles ipc{};
    if (!podlacz_ipc(ipc)){
        return 1;
    }

    struct sigaction sa{};
    sa.sa_handler = handler_kasa;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;
    if (sigaction(SIGTERM, &sa, nullptr) == -1 ||
        sigaction(SIGINT, &sa,nullptr) == -1 ) {
        perror("[KASA] Błąd sigaction");
        usun_ipc(ipc);
        return 1;
    }

    loguj_zdarzenie(ipc, "KASA", "START", "Kasa otwarta i czeka na klientów.");
    while (!g_koniec && !ipc.sala->ewakuacja) {
        KasaKomunikat req{};
        ssize_t bajty = msgrcv(ipc.msg_id, &req, sizeof(KasaKomunikat) - sizeof(long), MSG_REQ_KASA, 0);

        if (bajty == -1) {
            if (errno == EINTR) continue;
            if (errno == EIDRM || errno == EINVAL) break;
            perror("[KASA] Błąd msgrcv");
            break;
        }

        KasaKomunikat resp{};
        obsluz_rezerwacje(ipc, req, resp);

        if (resp.sukces) {
            loguj_zdarzenie(ipc, "KASA", "TRANSAKCJA", "Klient PID=" + std::to_string(req.pid_klienta) + " op=" + optostring(req.operacja) + " miejsce=" + std::to_string(req.idx_miejsca));
        }

        if (msgsnd(ipc.msg_id, &resp, sizeof(KasaKomunikat) - sizeof(long),0) == -1) {
            if (errno!=EINTR && errno!=EIDRM && errno!=EINVAL) {
                perror("[KASA] Bład msgsnd");
            }
        }
    }
    loguj_zdarzenie(ipc, "KASA","KONIEC", "Kasa kończy prace.");
    odlacz_ipc(ipc);
    return 0;
}
