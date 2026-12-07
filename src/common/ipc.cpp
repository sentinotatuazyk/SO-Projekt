#include "ipc.hpp"
#include <cstdio>
#include <cstdlib>
#include <cerrno>
#include <cstring>

static bool generuj_klucze(key_t& k_shm, key_t& k_sem, key_t& k_msg) {
    k_shm = ftok(".", 'K');
    k_sem = ftok(".", 'S');
    k_msg = ftok(".", 'M');
    if (k_shm == -1 || k_sem == -1 || k_msg == -1) {
        perror("Blad ftok");
        return false;
    }
    return true;
}

bool stworz_ipc(IpcHandles& ipc, int parter, int balkony, int pojemnosc_szatni, int timeout_ti) {
    key_t k_shm, k_sem, k_msg;
    if (!generuj_klucze(k_shm, k_sem, k_msg)) return false;

    int pojemnosc = parter + balkony + DOMYSLNE_LOZE;
    int liczba_sem = pojemnosc + LICZBA_SEM_SYS;

    // Minimalne prawa dostępu 0600 zgodnie z wytycznymi (pkt 4.1.d)
    ipc.shm_id = shmget(k_shm, sizeof(Sala), IPC_CREAT | IPC_EXCL | 0600);
    if (ipc.shm_id == -1) {
        perror("Blad shmget (IPC_CREAT)");
        return false;
    }

    ipc.sem_id = semget(k_sem, liczba_sem, IPC_CREAT | IPC_EXCL | 0600);
    if (ipc.sem_id == -1) {
        perror("Blad semget (IPC_CREAT)");
        usun_ipc(ipc);
        return false;
    }

    ipc.msg_id = msgget(k_msg, IPC_CREAT | IPC_EXCL | 0600);
    if (ipc.msg_id == -1) {
        perror("Blad msgget (IPC_CREAT)");
        usun_ipc(ipc);
        return false;
    }

    ipc.sala = static_cast<Sala*>(shmat(ipc.shm_id, nullptr, 0));
    if (ipc.sala == reinterpret_cast<void*>(-1)) {
        perror("Blad shmat");
        ipc.sala = nullptr;
        usun_ipc(ipc);
        return false;
    }

    std::memset(ipc.sala, 0, sizeof(Sala));
    ipc.sala->parter_miejsca = parter;
    ipc.sala->balkony_miejsca = balkony;
    ipc.sala->loze_miejsca = DOMYSLNE_LOZE;
    ipc.sala->pojemnosc_calkowita = pojemnosc;
    ipc.sala->wolne_miejsca = pojemnosc;
    ipc.sala->czas_rezerwacji_ti = timeout_ti;
    ipc.sala->kasa_otwarta = 1;
    ipc.sala->szatnia_otwarta = 1;
    ipc.sala->ewakuacja = 0;
    ipc.sala->etap = ETAP_PRZEDSPRZEDAZ;

    // Inicjalizacja semaforów dla każdego fotela (drobnoziarniste blokowanie = 1)
    semun arg{};
    arg.val = 1;
    for (int i = 0; i < pojemnosc; ++i) {
        if (semctl(ipc.sem_id, i, SETVAL, arg) == -1) {
            perror("Blad semctl fotela");
            usun_ipc(ipc);
            return false;
        }
        ipc.sala->miejsca[i].status = MIEJSCE_WOLNE;
        if (i < parter) {
            ipc.sala->miejsca[i].typ = MIEJSCE_PARTER;
            ipc.sala->miejsca[i].numer = i + 1;
        } else if (i < parter + balkony) {
            ipc.sala->miejsca[i].typ = MIEJSCE_BALKON;
            ipc.sala->miejsca[i].numer = i - parter + 1;
        } else {
            int idx_lozy = i - parter - balkony;
            ipc.sala->miejsca[i].typ = MIEJSCE_LOZA;
            ipc.sala->miejsca[i].numer = idx_lozy + 1;
            ipc.sala->miejsca[i].nr_lozy = (idx_lozy / MIEJSCA_W_LOZY) + 1;
        }
    }

    // Semafory systemowe
    int sys_vals[LICZBA_SEM_SYS] = {1, 1, pojemnosc_szatni, pojemnosc};
    for (int s = 0; s < LICZBA_SEM_SYS; ++s) {
        arg.val = sys_vals[s];
        if (semctl(ipc.sem_id, pojemnosc + s, SETVAL, arg) == -1) {
            perror("Blad semctl systemowego");
            usun_ipc(ipc);
            return false;
        }
    }
    return true;
}

bool podlacz_ipc(IpcHandles& ipc) {
    key_t k_shm, k_sem, k_msg;
    if (!generuj_klucze(k_shm, k_sem, k_msg)) return false;

    ipc.shm_id = shmget(k_shm, sizeof(Sala), 0600);
    ipc.sem_id = semget(k_sem, 0, 0600);
    ipc.msg_id = msgget(k_msg, 0600);
    if (ipc.shm_id == -1 || ipc.sem_id == -1 || ipc.msg_id == -1) {
        perror("Blad podlaczenia IPC");
        return false;
    }

    ipc.sala = static_cast<Sala*>(shmat(ipc.shm_id, nullptr, 0));
    if (ipc.sala == reinterpret_cast<void*>(-1)) {
        perror("Blad shmat w procesie potomnym");
        ipc.sala = nullptr;
        return false;
    }
    return true;
}

void odlacz_ipc(IpcHandles& ipc) {
    if (ipc.sala != nullptr) {
        if (shmdt(ipc.sala) == -1) perror("Blad shmdt");
        ipc.sala = nullptr;
    }
}

void usun_ipc(IpcHandles& ipc) {
    odlacz_ipc(ipc);
    if (ipc.shm_id != -1 && shmctl(ipc.shm_id, IPC_RMID, nullptr) == -1) perror("Blad shmctl IPC_RMID");
    if (ipc.sem_id != -1 && semctl(ipc.sem_id, 0, IPC_RMID) == -1) perror("Blad semctl IPC_RMID");
    if (ipc.msg_id != -1 && msgctl(ipc.msg_id, IPC_RMID, nullptr) == -1) perror("Blad msgctl IPC_RMID");
    ipc.shm_id = ipc.sem_id = ipc.msg_id = -1;
}

bool sem_opusc(int sem_id, int sem_num, bool nieblokujacy) {
    struct sembuf op{};
    op.sem_num = static_cast<unsigned short>(sem_num);
    op.sem_op = -1;
    op.sem_flg = nieblokujacy ? IPC_NOWAIT : 0;
    while (semop(sem_id, &op, 1) == -1) {
        if (errno == EINTR) continue;
        if (nieblokujacy && errno == EAGAIN) return false;
        if (errno != EIDRM && errno != EINVAL) perror("Blad semop (opusc)");
        return false;
    }
    return true;
}

void sem_podnies(int sem_id, int sem_num) {
    struct sembuf op{};
    op.sem_num = static_cast<unsigned short>(sem_num);
    op.sem_op = 1;
    op.sem_flg = 0;
    while (semop(sem_id, &op, 1) == -1) {
        if (errno == EINTR) continue;
        if (errno != EIDRM && errno != EINVAL) perror("Blad semop (podnies)");
        break;
    }
}
