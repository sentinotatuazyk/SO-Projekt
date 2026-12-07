
#include "common/ipc.hpp"
#include <sys/shm.h>
#include <random>
#include <iostream>

KasaKomunikat pakiet_zakupu(int idx, bool czy_opl) {
    KasaKomunikat req{};

    req.operacja = OP_REZERWACJA;
    req.idx_miejsca = idx;
    req.mtype = MSG_REQ_KASA; // Wykorzystanie poprawnego typu z config.hpp
    req.pid_klienta = getpid();

    if (req.idx_miejsca >= 0 && req.idx_miejsca < DOMYSLNY_PARTER) {
        req.preferencja = MIEJSCE_PARTER;
    } else if (req.idx_miejsca >= DOMYSLNY_PARTER && req.idx_miejsca < (DOMYSLNY_PARTER + DOMYSLNY_BALKON)) {
        req.preferencja = MIEJSCE_BALKON;
    } else {
        req.preferencja = MIEJSCE_LOZA;
    }
    req.oplacone = czy_opl;
    req.sukces = false;

    return req;
}

int main(){
    IpcHandles ipc{};
    if (!podlacz_ipc(ipc)) {
        std::cerr << "Blad podlaczenia do IPC" << std::endl;
        return 1;
    }

    std::cout << "[KLIENT " << getpid() << "] Podłączono do sali" << std::endl;

    if (!ipc.sala->kasa_otwarta || ipc.sala->ewakuacja) {
        std::cout << "[KLIENT " << getpid() << "] Kasa zamknieta lub ewakuacja!" << std::endl;
        odlacz_ipc(ipc);
        return 0;
    }

    std::random_device rd;
    std::mt19937 gen(rd());

    // Wykorzystujemy MAX_MIEJSC_LIMIT z config.hpp
    std::uniform_int_distribution<> distr_idx(0, MAX_MIEJSC_LIMIT - 1);
    std::uniform_int_distribution<> distr_opl(0, 1);

    bool czy_oplacone = distr_opl(gen);
    int idx_m = distr_idx(gen);

    KasaKomunikat req = pakiet_zakupu(idx_m, czy_oplacone);

    std::cout << "[KLIENT " << getpid() << "] Przesyłanie zapytania dla miejsca: " << idx_m << std::endl;

    // Tutaj można dodać logikę wysyłania do kolejki:
    // msgsnd(ipc.msg_id, &req, sizeof(KasaKomunikat) - sizeof(long), req.mtype);

    odlacz_ipc(ipc);
    return 0;
}
