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
static volatile sig_atomic_t g_timeout = 0;

void handler_posrednik(int sig){
    if(sig == SIGALRM) {
        g_timeout = 1;
    } else {
        g_koniec = 1;
    }
}

static const std::string poprawka_operacji(OperacjaKasy input) {
    switch (input) {
        case OP_OPLATA:{}
        case OP_REZERWACJA: return "OP_SPRZEDAZ_KLIENTOWI";
        case OP_ZWROT: return "OP_KUPNO_OD_KLIENTA";
    }
    return "Nieznana";
}

void obsluz_bilet(IpcHandles& ipc, const KasaKomunikat& req, KasaKomunikat&resp){
    resp.mtype = req.pid_klienta;
    resp.pid_klienta = req.pid_klienta;
    resp.operacja = req.operacja;
    resp.preferencja = req.preferencja;
    resp.idx_miejsca = req.operacja == OP_ZWROT ? req.idx_miejsca : -1;
    resp.sukces = false;
    resp.kwota = 0.0;

    const int pojemnosc = ipc.sala->pojemnosc_calkowita;
    const int sem_stan = pojemnosc + SEM_OFF_STAN_SALI;

    switch (req.operacja){
        // Korzystam z istniejącego enuma dla kasy, bilet musi byc odrazu oplacony do posrednika
        case OP_OPLATA:{}
        case OP_REZERWACJA:{
            for (int i = 0; i <pojemnosc; ++i){
                if (req.preferencja != BRAK && ipc.sala->miejsca[i].typ != req.preferencja) continue;

                Miejsce& m = ipc.sala->miejsca[i];
                if (m.pid_klienta == getpid()){
                    m.pid_klienta = req.pid_klienta;

                    if(sem_opusc(ipc.sem_id, sem_stan)) {
                        sem_podnies(ipc.sem_id, sem_stan);
                    }

                    resp.idx_miejsca = i;
                    resp.sukces = true;
                    resp.kwota = (ipc.sala->wolne_miejsca == 0) ? CENA_BAZOWA_BILETU * 1.1 : CENA_BAZOWA_BILETU * 0.9;

                    sem_podnies(ipc.sem_id, i);
                    break;
                }
                sem_podnies(ipc.sem_id, i);
            }
            break;
        }
        case OP_ZWROT:{ // Sprzedaz biletu klienta do posrednika
            int idx = req.idx_miejsca;
            if (idx < 0 || idx >= pojemnosc) break;

            if(!sem_opusc(ipc.sem_id, idx)) break;

            Miejsce& m = ipc.sala->miejsca[idx];
            if(m.status == MIEJSCE_SPRZEDANE && m.pid_klienta == req.pid_klienta) {
                m.pid_klienta = getpid();

                if (sem_opusc(ipc.sem_id, sem_stan)) {
                    sem_podnies(ipc.sem_id,sem_stan);
                }
                resp.idx_miejsca = idx;
                resp.sukces = true;
                resp.kwota = CENA_BAZOWA_BILETU * 0.5;
            }
            sem_podnies(ipc.sem_id, idx);
            break;
        }
    }
}


int main(){
    IpcHandles ipc{};

    if (!podlacz_ipc(ipc)) {
        return 1;
    }

    struct sigaction sa{};
    sa.sa_handler = handler_posrednik;
    sigemptyset(&sa.sa_mask);
    if (sigaction(SIGTERM, &sa, nullptr) == -1 ||
        sigaction(SIGINT, &sa, nullptr) == -1) {
            perror("[POSREDNIK] Błąd sigaction");
            odlacz_ipc(ipc);
            return 1;
        }

    loguj_zdarzenie(ipc, "POSREDNIK", "START", "Pośrednik gotowy i czeka na klientów.");
    while(!g_koniec) {
        KasaKomunikat req{};
        ssize_t bajty = msgrcv(ipc.msg_id, &req, sizeof(KasaKomunikat) - sizeof(long), MSG_REQ_POSREDNIK, 0);

        if (bajty == -1) {
            if (errno == EINTR) continue;
            if (errno == EIDRM || errno == EINVAL) break;
            perror("[POSREDNIK] Błąd msgrcv");
            break;
        }

        KasaKomunikat resp{};
        obsluz_bilet(ipc,req,resp);

        if (resp.sukces) {
            loguj_zdarzenie(ipc, "POSREDNIK", "TRANSAKCJA","Klient PID=" + std::to_string(resp.pid_klienta) + " op=" + poprawka_operacji(resp.operacja) + " miejsce=" + std::to_string(resp.idx_miejsca));
        }

        if (msgsnd(ipc.msg_id, &resp, sizeof(KasaKomunikat) - sizeof(long),0) == -1) {
            if (errno != EINTR && errno !=EIDRM && errno != EINVAL) {
                perror("[POSREDNIK] Błąd msgsnd");
            }
        }
    }
    loguj_zdarzenie(ipc,"POSREDNIK","KONIEC", "Pośrednik kończy prace.");
    odlacz_ipc(ipc);
    return 0;
}
