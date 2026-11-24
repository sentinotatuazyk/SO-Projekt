#include "klient.hpp"
#include "main.hpp"
#include <sys/shm.h>
#include <random>

KasaKomunikat pakiet_zakupu(int idx, bool czy_opl) {
    KasaKomunikat req{};

    req.operacja = OP_REZERWACJA;
    req.idx_miejsca = idx;
    req.mtype = TYP_ZAPYTANIE_DO_KASY;
    req.pid_klienta = getpid();
    if (req.idx_miejsca >=0 &&  req.idx_miejsca < PARTER_MIEJSCA ){
        req.preferencja = Parter;
    } else if (req.idx_miejsca >= PARTER_MIEJSCA && req.idx_miejsca < (PARTER_MIEJSCA+BALKONY_MIEJSCA)) {
        req.preferencja = Balkon;
    } else {
        req.preferencja = Loza;
    }
    req.oplacone = czy_opl;
    req.sukces = false;

    return req;

}

int main(){
    if (!podlacz_zasoby()) return 1;

    std::cout <<"[KLIENT " << getpid() << "] Podłączono do sali\n";

    if (!sala->kasa_otwarta || sala->ewakuacja) {
        std::cout << "[KLIENT " << getpid() <<"] Kasa zamknieta lub ewakuacja!\n";
        shmdt(sala);
        return 0;
    }

    std::random_device rd;
    std::seed_seq seq{rd(),rd(),rd(),rd()};
    std::mt19937 gen(seq);

    std::uniform_int_distribution<> distr_idx(1,210);
    std::uniform_int_distribution<> distr_opl(0,1);

    bool czy_oplacone = distr_opl(gen);
    int idx_m = distr_idx(gen);
    KasaKomunikat req = pakiet_zakupu(idx_m, czy_oplacone);






    return 0;
}
