#include "common/ipc.hpp"
#include "common/logger.hpp"
#include <csignal>
#include <cerrno>
#include <cstdlib>
#include <ctime>
#include <random>
#include <string>
#include <unistd.h>

static volatile sig_atomic_t g_koniec = 0;
static volatile sig_atomic_t g_timeout = 0;

void handler_klient(int sig) {
    if (sig == SIGALRM) {
        g_timeout = 1;
    } else {
        g_koniec = 1;
    }
}

static const char* nazwa_strefy(TypMiejsca typ) {
    switch (typ) {
        case MIEJSCE_PARTER: return "Parter";
        case MIEJSCE_BALKON: return "Balkon";
        case MIEJSCE_LOZA:   return "Loza";
        case BRAK:           return "Brak";
    }
    return "Nieznana";
}

static bool wyslij_zapytanie(const IpcHandles& ipc, long typ_uslugi,
                             OperacjaKasy op, TypMiejsca pref,
                             int idx_miejsca, bool oplacone,
                             KasaKomunikat& resp, int limit_sekund = 3) {
    if (g_koniec || ipc.sala->ewakuacja) return false;

    KasaKomunikat req{};
    req.mtype = typ_uslugi;
    req.pid_klienta = getpid();
    req.operacja = op;
    req.preferencja = pref;
    req.idx_miejsca = idx_miejsca;
    req.oplacone = oplacone;
    req.sukces = false;
    req.kwota = 0.0;

    while (msgsnd(ipc.msg_id, &req, sizeof(KasaKomunikat) - sizeof(long), 0) == -1) {
        if (errno == EINTR) {
            if (g_koniec || ipc.sala->ewakuacja) return false;
            continue;
        }
        if (errno != EIDRM && errno != EINVAL) {
            perror("[KLIENT] Blad msgsnd");
        }
        return false;
    }

    g_timeout = 0;
    alarm(static_cast<unsigned int>(limit_sekund));

    while (true) {
        ssize_t bajty = msgrcv(ipc.msg_id, &resp, sizeof(KasaKomunikat) - sizeof(long), getpid(), 0);
        if (bajty >= 0) {
            alarm(0);
            return true;
        }
        if (errno == EINTR) {
            if (g_koniec || ipc.sala->ewakuacja || g_timeout) {
                alarm(0);
                return false;
            }
            continue;
        }
        alarm(0);
        if (errno != EIDRM && errno != EINVAL) {
            perror("[KLIENT] Blad msgrcv");
        }
        return false;
    }
}

static bool czekaj_sekundy(const IpcHandles& ipc, int sekundy) {
    for (int i = 0; i < sekundy; ++i) {
        if (g_koniec || ipc.sala->ewakuacja) return false;
        sleep(1);
    }
    return !g_koniec && !ipc.sala->ewakuacja;
}

int main() {
    IpcHandles ipc{};
    if (!podlacz_ipc(ipc)) {
        return 1;
    }

    struct sigaction sa{};
    sa.sa_handler = handler_klient;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;
    if (sigaction(SIGTERM, &sa, nullptr) == -1 ||
        sigaction(SIGINT, &sa, nullptr) == -1 ||
        sigaction(SIG_DYREKTOR_3, &sa, nullptr) == -1 ||
        sigaction(SIGALRM, &sa, nullptr) == -1) {
        perror("[KLIENT] Blad sigaction");
        odlacz_ipc(ipc);
        return 1;
    }

    std::random_device rd;
    std::seed_seq seed{rd(), static_cast<unsigned int>(getpid()), static_cast<unsigned int>(std::time(nullptr))};
    std::mt19937 gen(seed);

    std::uniform_int_distribution<> los_strefa(0, 2);
    std::uniform_int_distribution<> los_procent(1, 100);
    std::uniform_int_distribution<> los_czas(1, 3);

    TypMiejsca preferencja = static_cast<TypMiejsca>(los_strefa(gen));
    bool mam_bilet = false;
    bool kupiony_u_posrednika = false;
    int moj_fotel = -1;

    if (ipc.sala->kasa_otwarta && !ipc.sala->ewakuacja && ipc.sala->etap < ETAP_GONG_3) {
        // 70% klientów płaci od razu, 30% zakłada rezerwację czasową na czas Ti
        bool plac_od_razu = (los_procent(gen) <= 70);
        KasaKomunikat resp{};

        if (wyslij_zapytanie(ipc, MSG_REQ_KASA, OP_REZERWACJA, preferencja, -1, plac_od_razu, resp) && resp.sukces) {
            moj_fotel = resp.idx_miejsca;
            if (plac_od_razu) {
                mam_bilet = true;
                loguj_zdarzenie(ipc, "KLIENT", "ZAKUP",
                    "Kupiono bilet w kasie (" + std::string(nazwa_strefy(preferencja)) +
                    ", miejsce=" + std::to_string(moj_fotel) + ")");
            } else {
                loguj_zdarzenie(ipc, "KLIENT", "REZERWACJA",
                    "Zarezerwowano miejsce=" + std::to_string(moj_fotel) + " na czas Ti.");

                // Połowa rezerwujących płaci w terminie, połowa przekracza czas Ti
                int czas_zwloki = (los_procent(gen) <= 50) ? 1 : (ipc.sala->czas_rezerwacji_ti + 2);
                if (czekaj_sekundy(ipc, czas_zwloki)) {
                    KasaKomunikat resp_opl{};
                    if (wyslij_zapytanie(ipc, MSG_REQ_KASA, OP_OPLATA, preferencja, moj_fotel, true, resp_opl) && resp_opl.sukces) {
                        mam_bilet = true;
                        loguj_zdarzenie(ipc, "KLIENT", "OPLATA",
                            "Oplacono rezerwacje miejsca=" + std::to_string(moj_fotel));
                    } else {
                        loguj_zdarzenie(ipc, "KLIENT", "TIMEOUT_REZ",
                            "Rezerwacja miejsca=" + std::to_string(moj_fotel) + " wygasla po czasie Ti.");
                        moj_fotel = -1;
                    }
                }
            }
        }
    }

    if (mam_bilet && !ipc.sala->ewakuacja && los_procent(gen) <= 15) {
        KasaKomunikat resp{};
        if (ipc.sala->etap == ETAP_PRZEDSPRZEDAZ && ipc.sala->kasa_otwarta) {
            if (wyslij_zapytanie(ipc, MSG_REQ_KASA, OP_ZWROT, preferencja, moj_fotel, true, resp) && resp.sukces) {
                loguj_zdarzenie(ipc, "KLIENT", "ZWROT_KASA",
                    "Zwrocono bilet do kasy (prowizja 10%, zwrot=" + std::to_string(static_cast<int>(resp.kwota)) + " PLN).");
                odlacz_ipc(ipc);
                return 0;
            }
        } else if (ipc.sala->etap == ETAP_OSTATNIE_24H) {
            if (wyslij_zapytanie(ipc, MSG_REQ_POSREDNIK, OP_ZWROT, preferencja, moj_fotel, true, resp) && resp.sukces) {
                loguj_zdarzenie(ipc, "KLIENT", "ODSPRZEDAZ",
                    "Odsprzedano bilet posrednikowi w ostatnich 24h (prowizja 50%).");
                odlacz_ipc(ipc);
                return 0;
            }
        }
    }

    if (!mam_bilet && !ipc.sala->ewakuacja && ipc.sala->etap <= ETAP_GONG_3) {
        KasaKomunikat resp{};
        if (wyslij_zapytanie(ipc, MSG_REQ_POSREDNIK, OP_REZERWACJA, preferencja, -1, true, resp, 2) && resp.sukces) {
            mam_bilet = true;
            kupiony_u_posrednika = true;
            moj_fotel = resp.idx_miejsca;
            loguj_zdarzenie(ipc, "KLIENT", "ZAKUP_POSREDNIK",
                "Kupiono bilet od posrednika (miejsce=" + std::to_string(moj_fotel) +
                ", cena=" + std::to_string(static_cast<int>(resp.kwota)) + " PLN).");
        } else {
            loguj_zdarzenie(ipc, "KLIENT", "REZYGNACJA", "Brak wolnych biletow - klient odchodzi.");
            odlacz_ipc(ipc);
            return 0;
        }
    }

    if (!mam_bilet || g_koniec || ipc.sala->ewakuacja) {
        odlacz_ipc(ipc);
        return 0;
    }

    const int pojemnosc = ipc.sala->pojemnosc_calkowita;
    const int sem_stan = pojemnosc + SEM_OFF_STAN_SALI;
    const int sem_foyer = pojemnosc + SEM_OFF_FOYER;

    while (!g_koniec && !ipc.sala->ewakuacja && ipc.sala->etap < ETAP_GONG_1 && !kupiony_u_posrednika) {
        sleep(1);
    }

    if (g_koniec || ipc.sala->ewakuacja || ipc.sala->etap > ETAP_GONG_3) {
        loguj_zdarzenie(ipc, "KLIENT", "WYJSCIE", "Opuszcza budynek przed wejsciem do Foyer.");
        odlacz_ipc(ipc);
        return 0;
    }

    if (!sem_opusc(ipc.sem_id, sem_foyer)) {
        odlacz_ipc(ipc);
        return 0;
    }

    KasaKomunikat resp_kontrola{};
    bool w_foyer = wyslij_zapytanie(ipc, MSG_REQ_KONTROLA, OP_REZERWACJA, preferencja, moj_fotel, true, resp_kontrola, 2);
    if (!w_foyer || !resp_kontrola.sukces) {
        sem_podnies(ipc.sem_id, sem_foyer);
        loguj_zdarzenie(ipc, "KLIENT", "ODMOWA_WEJSCIA", "Kontrola nie wpuscila klienta do Foyer.");
        odlacz_ipc(ipc);
        return 0;
    }

    if (sem_opusc(ipc.sem_id, sem_stan)) {
        ipc.sala->osoby_w_foyer++;
        sem_podnies(ipc.sem_id, sem_stan);
    }
    loguj_zdarzenie(ipc, "KLIENT", "FOYER", "Przeszedl kontrole biletow i wszedl do Foyer.");

    bool oddal_do_szatni = false;
    int numer_zetonu = -1;
    if (ipc.sala->szatnia_otwarta && !ipc.sala->ewakuacja) {
        KasaKomunikat resp_szatnia{};
        if (wyslij_zapytanie(ipc, MSG_REQ_SZATNIA, OP_REZERWACJA, preferencja, moj_fotel, true, resp_szatnia, 2) && resp_szatnia.sukces) {
            oddal_do_szatni = true;
            numer_zetonu = resp_szatnia.idx_miejsca;
            loguj_zdarzenie(ipc, "KLIENT", "SZATNIA_ODDANIE",
                "Oddal odziez do szatni, otrzymal zeton nr " + std::to_string(numer_zetonu));
        }
    }

    int zachowanie = los_procent(gen);
    EtapKoncertu docelowy_gong = (zachowanie <= 90) ? ETAP_GONG_1 :
                                 (zachowanie <= 99) ? ETAP_GONG_2 : ETAP_GONG_3;

    while (!g_koniec && !ipc.sala->ewakuacja && ipc.sala->etap < docelowy_gong) {
        sleep(1);
    }

    bool na_sali = false;
    if (!g_koniec && !ipc.sala->ewakuacja && ipc.sala->etap < ETAP_GONG_3) {
        // Zdążył przed 3. gongiem - przechodzi z Foyer na Salę
        if (sem_opusc(ipc.sem_id, sem_stan)) {
            ipc.sala->osoby_w_foyer--;
            ipc.sala->osoby_na_sali++;
            sem_podnies(ipc.sem_id, sem_stan);
        }
        sem_podnies(ipc.sem_id, sem_foyer);
        w_foyer = false;
        na_sali = true;

        loguj_zdarzenie(ipc, "KLIENT", "WEJSCIE_SALA",
            "Wszedl na sale po gongu (etap=" + std::to_string(ipc.sala->etap) +
            ", miejsce=" + std::to_string(moj_fotel) + ").");
    } else if (!g_koniec && !ipc.sala->ewakuacja) {
        loguj_zdarzenie(ipc, "KLIENT", "SPOZNIENIE",
            "Trzeci gong - drzwi zamkniete, klient nie zdazyl wejsc na sale.");
    }

    while (!g_koniec && !ipc.sala->ewakuacja && ipc.sala->etap < ETAP_KONIEC) {
        sleep(1);
    }

    if (na_sali) {
        if (sem_opusc(ipc.sem_id, sem_stan)) {
            ipc.sala->osoby_na_sali--;
            sem_podnies(ipc.sem_id, sem_stan);
        }
    }
    if (w_foyer) {
        if (sem_opusc(ipc.sem_id, sem_stan)) {
            ipc.sala->osoby_w_foyer--;
            sem_podnies(ipc.sem_id, sem_stan);
        }
        sem_podnies(ipc.sem_id, sem_foyer);
    }

    if (oddal_do_szatni) {
        KasaKomunikat resp_odbior{};
        wyslij_zapytanie(ipc, MSG_REQ_SZATNIA, OP_ZWROT, preferencja, numer_zetonu, true, resp_odbior, 1);
    }

    if (ipc.sala->ewakuacja) {
        loguj_zdarzenie(ipc, "KLIENT", "EWAKUACJA", "Natychmiastowa ewakuacja z budynku!");
    } else {
        loguj_zdarzenie(ipc, "KLIENT", "WYJSCIE_KONIEC", "Opuszcza budynek po koncercie.");
    }

    odlacz_ipc(ipc);
    return 0;
}
