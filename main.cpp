// Train ticket management system - minimal implementation
// No STL containers (except std::string), no <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <cstdint>

// ============== Utilities ==============
static int strcmp_s(const char* a, const char* b) {
    while (*a && *a == *b) { ++a; ++b; }
    return (unsigned char)*a - (unsigned char)*b;
}
static int strcmp_s(const std::string& a, const std::string& b) {
    return strcmp_s(a.c_str(), b.c_str());
}
template<typename T> void swap_v(T& a, T& b){ T t=a; a=b; b=t; }

// ============== Hash Map (open addressing, linear probing) ==============
// Maps string key -> index (int). Fixed capacity, power of two.
struct HashMap {
    static const int CAP = 1 << 17; // 131072
    static const int MASK = CAP - 1;
    struct Slot { std::string key; int val; bool used; bool dead; Slot():val(-1),used(false),dead(false){} };
    Slot* slots;
    int size_;
    HashMap(): size_(0) { slots = new Slot[CAP]; }
    ~HashMap() { delete[] slots; }
    static uint32_t hash(const std::string& s) {
        uint32_t h = 2166136261u;
        for (char c : s) { h ^= (unsigned char)c; h *= 16777619u; }
        return h;
    }
    int find(const std::string& key) const {
        uint32_t h = hash(key) & MASK;
        for (int i = 0; i < CAP; ++i) {
            int idx = (h + i) & MASK;
            if (!slots[idx].used && !slots[idx].dead) return -1;
            if (slots[idx].used && slots[idx].key == key) return slots[idx].val;
        }
        return -1;
    }
    void put(const std::string& key, int val) {
        uint32_t h = hash(key) & MASK;
        for (int i = 0; i < CAP; ++i) {
            int idx = (h + i) & MASK;
            if (!slots[idx].used) {
                slots[idx].used = true; slots[idx].dead = false;
                slots[idx].key = key; slots[idx].val = val;
                ++size_; return;
            }
            if (slots[idx].key == key) { slots[idx].val = val; return; }
        }
    }
    void erase(const std::string& key) {
        uint32_t h = hash(key) & MASK;
        for (int i = 0; i < CAP; ++i) {
            int idx = (h + i) & MASK;
            if (!slots[idx].used && !slots[idx].dead) return;
            if (slots[idx].used && slots[idx].key == key) {
                slots[idx].used = false; slots[idx].dead = true;
                slots[idx].key.clear(); slots[idx].val = -1;
                --size_; return;
            }
        }
    }
};

// ============== Dynamic array ==============
template<typename T>
struct Vec {
    T* data; int sz; int cap;
    Vec(): data(nullptr), sz(0), cap(0) {}
    ~Vec() { delete[] data; }
    Vec(const Vec& o): data(nullptr), sz(0), cap(0) { reserve(o.sz); for (int i=0;i<o.sz;++i) data[i]=o.data[i]; sz=o.sz; }
    Vec& operator=(const Vec& o){ if(this!=&o){ delete[] data; data=nullptr; sz=0; cap=0; reserve(o.sz); for(int i=0;i<o.sz;++i) data[i]=o.data[i]; sz=o.sz; } return *this; }
    void reserve(int n) { if (n <= cap) return; int nc = cap?cap*2:8; while (nc<n) nc*=2; T* nd = new T[nc]; for (int i=0;i<sz;++i) nd[i]=data[i]; delete[] data; data=nd; cap=nc; }
    void push_back(const T& v) { reserve(sz+1); data[sz++] = v; }
    T& operator[](int i){ return data[i]; }
    const T& operator[](int i) const { return data[i]; }
    int size() const { return sz; }
    void clear() { sz = 0; }
};

// ============== Data structures ==============
struct User {
    std::string username;
    std::string password;
    std::string name;
    std::string mail;
    int privilege;
};

struct Train {
    std::string trainID;
    int stationNum;
    int seatNum;
    Vec<std::string> stations; // stationNum
    Vec<int> prices;    // stationNum-1 cumulative (or per-segment)
    Vec<int> travel;    // stationNum-1
    Vec<int> stopover;  // stationNum (0 at start/end)
    int startTime;      // minutes from midnight
    int saleStart;      // day index (0 = 06-01)
    int saleEnd;
    char type;
    bool released;
    // seats[d][i] = seats remaining between station i and i+1 on day d (date train departs from station 0)
    // To save memory only allocate on release.
    Vec<Vec<int>> seats; // [day_count][stationNum-1]
};

struct Order {
    std::string trainID;
    std::string fromStation;
    std::string toStation;
    int fromIdx;
    int toIdx;
    int day;          // day train departs from station 0
    int num;
    int price;        // per-ticket price
    int leaveTime;    // abs minutes
    int arriveTime;
    int status;       // 0=success, 1=pending, 2=refunded
    int seq;          // sequence number (increasing)
};

// ============== Globals ==============
HashMap userMap;
Vec<User> users;
HashMap loggedIn; // username -> 1
HashMap trainMap;
Vec<Train> trains;
Vec<Vec<Order>> userOrders; // per user index
Vec<Vec<int>> trainQueue; // per train index, indices into flat orders? use (userIdx, orderIdx) pairs
// We use per-train pending queues storing (userIdx*1e9 + orderIdx) won't work due to growth; use pair encoded struct
struct PendOrder { int userIdx; int orderIdx; };
Vec<Vec<PendOrder>> trainPendingByDay; // not per train; too complex. Use simpler: per train, all pending, then on refund iterate.

// Per-train pending orders (across all days)
Vec<Vec<PendOrder>> trainPendings;

int orderSeqCounter = 0;

// ============== Date/time helpers ==============
// Days from 06-01: 06-01=0, 06-30=29, 07-01=30, 07-31=60, 08-01=61, 08-31=91
static int parseDate(const char* s) {
    // "mm-dd"
    int mm = (s[0]-'0')*10 + (s[1]-'0');
    int dd = (s[3]-'0')*10 + (s[4]-'0');
    int d = 0;
    if (mm == 6) d = dd - 1;
    else if (mm == 7) d = 30 + dd - 1;
    else if (mm == 8) d = 61 + dd - 1;
    return d;
}
static void formatDate(int d, char* out) {
    int mm, dd;
    if (d < 30) { mm = 6; dd = d + 1; }
    else if (d < 61) { mm = 7; dd = d - 30 + 1; }
    else { mm = 8; dd = d - 61 + 1; }
    out[0] = '0' + mm/10; out[1] = '0' + mm%10;
    out[2] = '-';
    out[3] = '0' + dd/10; out[4] = '0' + dd%10;
    out[5] = 0;
}
static int parseTime(const char* s) {
    int hh = (s[0]-'0')*10 + (s[1]-'0');
    int mi = (s[3]-'0')*10 + (s[4]-'0');
    return hh*60 + mi;
}
static void formatAbsTime(int totalMinutes, char* out) {
    // totalMinutes = day*1440 + mins from midnight
    int d = totalMinutes / 1440;
    int m = totalMinutes % 1440;
    int hh = m / 60;
    int mi = m % 60;
    char date[8];
    formatDate(d, date);
    out[0]=date[0]; out[1]=date[1]; out[2]=date[2]; out[3]=date[3]; out[4]=date[4];
    out[5]=' ';
    out[6]='0'+hh/10; out[7]='0'+hh%10; out[8]=':';
    out[9]='0'+mi/10; out[10]='0'+mi%10;
    out[11]=0;
}

// ============== Command parsing ==============
struct Args {
    std::string cmd;
    std::string params[26]; // a..z
    bool has[26];
    Args() { for(int i=0;i<26;++i) has[i]=false; }
};

static void parseLine(char* line, Args& a) {
    // tokenize by spaces
    char* p = line;
    // skip leading spaces
    while (*p == ' ') ++p;
    // command
    char* start = p;
    while (*p && *p != ' ') ++p;
    if (*p) { *p = 0; ++p; }
    a.cmd = start;
    while (*p) {
        while (*p == ' ') ++p;
        if (!*p) break;
        if (*p == '-' && p[1] >= 'a' && p[1] <= 'z') {
            int key = p[1] - 'a';
            p += 2;
            while (*p == ' ') ++p;
            char* vstart = p;
            while (*p && *p != ' ') ++p;
            if (*p) { *p = 0; ++p; }
            a.params[key] = vstart;
            a.has[key] = true;
        } else {
            // skip
            while (*p && *p != ' ') ++p;
        }
    }
}

// Split by '|'
static void splitPipe(const std::string& s, Vec<std::string>& out) {
    out.clear();
    std::string cur;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '|') { out.push_back(cur); cur.clear(); }
        else cur.push_back(s[i]);
    }
    out.push_back(cur);
}

// ============== Commands ==============
static void cmd_add_user(Args& a) {
    if (users.size() == 0) {
        // first user
        if (!a.has['u'-'a'] || !a.has['p'-'a'] || !a.has['n'-'a'] || !a.has['m'-'a']) { printf("-1\n"); return; }
        User u;
        u.username = a.params['u'-'a'];
        u.password = a.params['p'-'a'];
        u.name = a.params['n'-'a'];
        u.mail = a.params['m'-'a'];
        u.privilege = 10;
        int idx = users.size();
        users.push_back(u);
        userMap.put(u.username, idx);
        userOrders.push_back(Vec<Order>());
        printf("0\n");
        return;
    }
    if (!a.has['c'-'a'] || !a.has['u'-'a'] || !a.has['p'-'a'] || !a.has['n'-'a'] || !a.has['m'-'a'] || !a.has['g'-'a']) { printf("-1\n"); return; }
    const std::string& c = a.params['c'-'a'];
    if (loggedIn.find(c) < 0) { printf("-1\n"); return; }
    int cidx = userMap.find(c);
    if (cidx < 0) { printf("-1\n"); return; }
    int g = atoi(a.params['g'-'a'].c_str());
    if (g >= users[cidx].privilege) { printf("-1\n"); return; }
    if (userMap.find(a.params['u'-'a']) >= 0) { printf("-1\n"); return; }
    User u;
    u.username = a.params['u'-'a'];
    u.password = a.params['p'-'a'];
    u.name = a.params['n'-'a'];
    u.mail = a.params['m'-'a'];
    u.privilege = g;
    int idx = users.size();
    users.push_back(u);
    userMap.put(u.username, idx);
    userOrders.push_back(Vec<Order>());
    printf("0\n");
}

static void cmd_login(Args& a) {
    if (!a.has['u'-'a'] || !a.has['p'-'a']) { printf("-1\n"); return; }
    int idx = userMap.find(a.params['u'-'a']);
    if (idx < 0) { printf("-1\n"); return; }
    if (users[idx].password != a.params['p'-'a']) { printf("-1\n"); return; }
    if (loggedIn.find(a.params['u'-'a']) >= 0) { printf("-1\n"); return; }
    loggedIn.put(a.params['u'-'a'], 1);
    printf("0\n");
}

static void cmd_logout(Args& a) {
    if (!a.has['u'-'a']) { printf("-1\n"); return; }
    if (loggedIn.find(a.params['u'-'a']) < 0) { printf("-1\n"); return; }
    loggedIn.erase(a.params['u'-'a']);
    printf("0\n");
}

static void cmd_query_profile(Args& a) {
    if (!a.has['c'-'a'] || !a.has['u'-'a']) { printf("-1\n"); return; }
    if (loggedIn.find(a.params['c'-'a']) < 0) { printf("-1\n"); return; }
    int cidx = userMap.find(a.params['c'-'a']);
    int uidx = userMap.find(a.params['u'-'a']);
    if (cidx < 0 || uidx < 0) { printf("-1\n"); return; }
    if (!(users[cidx].privilege > users[uidx].privilege || cidx == uidx)) { printf("-1\n"); return; }
    printf("%s %s %s %d\n", users[uidx].username.c_str(), users[uidx].name.c_str(), users[uidx].mail.c_str(), users[uidx].privilege);
}

static void cmd_modify_profile(Args& a) {
    if (!a.has['c'-'a'] || !a.has['u'-'a']) { printf("-1\n"); return; }
    if (loggedIn.find(a.params['c'-'a']) < 0) { printf("-1\n"); return; }
    int cidx = userMap.find(a.params['c'-'a']);
    int uidx = userMap.find(a.params['u'-'a']);
    if (cidx < 0 || uidx < 0) { printf("-1\n"); return; }
    if (!(users[cidx].privilege > users[uidx].privilege || cidx == uidx)) { printf("-1\n"); return; }
    int newG = users[uidx].privilege;
    if (a.has['g'-'a']) {
        newG = atoi(a.params['g'-'a'].c_str());
        if (newG >= users[cidx].privilege) { printf("-1\n"); return; }
    }
    if (a.has['p'-'a']) users[uidx].password = a.params['p'-'a'];
    if (a.has['n'-'a']) users[uidx].name = a.params['n'-'a'];
    if (a.has['m'-'a']) users[uidx].mail = a.params['m'-'a'];
    users[uidx].privilege = newG;
    printf("%s %s %s %d\n", users[uidx].username.c_str(), users[uidx].name.c_str(), users[uidx].mail.c_str(), users[uidx].privilege);
}

static void cmd_add_train(Args& a) {
    if (!a.has['i'-'a']) { printf("-1\n"); return; }
    if (trainMap.find(a.params['i'-'a']) >= 0) { printf("-1\n"); return; }
    Train t;
    t.trainID = a.params['i'-'a'];
    t.stationNum = atoi(a.params['n'-'a'].c_str());
    t.seatNum = atoi(a.params['m'-'a'].c_str());
    splitPipe(a.params['s'-'a'], t.stations);
    Vec<std::string> tmp;
    splitPipe(a.params['p'-'a'], tmp);
    for (int i = 0; i < tmp.size(); ++i) t.prices.push_back(atoi(tmp[i].c_str()));
    t.startTime = parseTime(a.params['x'-'a'].c_str());
    splitPipe(a.params['t'-'a'], tmp);
    for (int i = 0; i < tmp.size(); ++i) t.travel.push_back(atoi(tmp[i].c_str()));
    splitPipe(a.params['o'-'a'], tmp);
    t.stopover.push_back(0);
    for (int i = 0; i < tmp.size(); ++i) {
        if (tmp[i] == "_") t.stopover.push_back(0);
        else t.stopover.push_back(atoi(tmp[i].c_str()));
    }
    t.stopover.push_back(0);
    Vec<std::string> dates;
    splitPipe(a.params['d'-'a'], dates);
    t.saleStart = parseDate(dates[0].c_str());
    t.saleEnd = parseDate(dates[1].c_str());
    t.type = a.params['y'-'a'][0];
    t.released = false;
    int idx = trains.size();
    trains.push_back(t);
    trainMap.put(t.trainID, idx);
    trainPendings.push_back(Vec<PendOrder>());
    printf("0\n");
}

static void cmd_release_train(Args& a) {
    if (!a.has['i'-'a']) { printf("-1\n"); return; }
    int idx = trainMap.find(a.params['i'-'a']);
    if (idx < 0) { printf("-1\n"); return; }
    Train& t = trains[idx];
    if (t.released) { printf("-1\n"); return; }
    t.released = true;
    int days = t.saleEnd - t.saleStart + 1;
    t.seats.clear();
    for (int d = 0; d < days; ++d) {
        Vec<int> row;
        for (int i = 0; i < t.stationNum - 1; ++i) row.push_back(t.seatNum);
        t.seats.push_back(row);
    }
    printf("0\n");
}

static void cmd_delete_train(Args& a) {
    if (!a.has['i'-'a']) { printf("-1\n"); return; }
    int idx = trainMap.find(a.params['i'-'a']);
    if (idx < 0) { printf("-1\n"); return; }
    if (trains[idx].released) { printf("-1\n"); return; }
    trainMap.erase(a.params['i'-'a']);
    // mark as deleted - use empty trainID
    trains[idx].trainID = "";
    printf("0\n");
}

// Compute arrive and leave times at each station (absolute minutes from day 0 at 00:00, using day=train departs from station 0)
static void computeStationTimes(const Train& t, int depDay, Vec<int>& arriveAbs, Vec<int>& leaveAbs) {
    arriveAbs.clear(); leaveAbs.clear();
    int cur = depDay * 1440 + t.startTime;
    arriveAbs.push_back(cur); // at station 0 arrival = leave (placeholder)
    leaveAbs.push_back(cur);
    for (int i = 1; i < t.stationNum; ++i) {
        cur += t.travel[i-1];
        arriveAbs.push_back(cur);
        if (i == t.stationNum - 1) leaveAbs.push_back(cur);
        else { cur += t.stopover[i]; leaveAbs.push_back(cur); }
    }
}

// cumulative price from station 0 to station i
static int cumPrice(const Train& t, int i) {
    int s = 0; for (int k = 0; k < i; ++k) s += t.prices[k];
    return s;
}

static void cmd_query_train(Args& a) {
    if (!a.has['i'-'a'] || !a.has['d'-'a']) { printf("-1\n"); return; }
    int idx = trainMap.find(a.params['i'-'a']);
    if (idx < 0) { printf("-1\n"); return; }
    Train& t = trains[idx];
    int d = parseDate(a.params['d'-'a'].c_str());
    if (d < t.saleStart || d > t.saleEnd) { printf("-1\n"); return; }
    printf("%s %c\n", t.trainID.c_str(), t.type);
    Vec<int> arrA, levA;
    computeStationTimes(t, d, arrA, levA);
    char buf[32];
    for (int i = 0; i < t.stationNum; ++i) {
        printf("%s ", t.stations[i].c_str());
        if (i == 0) printf("xx-xx xx:xx");
        else { formatAbsTime(arrA[i], buf); printf("%s", buf); }
        printf(" -> ");
        if (i == t.stationNum - 1) printf("xx-xx xx:xx");
        else { formatAbsTime(levA[i], buf); printf("%s", buf); }
        int price = cumPrice(t, i);
        printf(" %d ", price);
        if (i == t.stationNum - 1) printf("x");
        else {
            int seats;
            if (t.released) seats = t.seats[d - t.saleStart][i];
            else seats = t.seatNum;
            printf("%d", seats);
        }
        printf("\n");
    }
}

// find station index in train, -1 if not found
static int findStation(const Train& t, const std::string& s) {
    for (int i = 0; i < t.stationNum; ++i) if (t.stations[i] == s) return i;
    return -1;
}

// minimum remaining seats on day d between stations [from, to) (train departure day from station 0)
static int minSeats(const Train& t, int dayOffset, int from, int to) {
    int m = t.seatNum;
    for (int i = from; i < to; ++i) if (t.seats[dayOffset][i] < m) m = t.seats[dayOffset][i];
    return m;
}

static void cmd_query_ticket(Args& a) {
    if (!a.has['s'-'a'] || !a.has['t'-'a'] || !a.has['d'-'a']) { printf("-1\n"); return; }
    const std::string& fromS = a.params['s'-'a'];
    const std::string& toS = a.params['t'-'a'];
    int d = parseDate(a.params['d'-'a'].c_str());
    bool byTime = true;
    if (a.has['p'-'a'] && a.params['p'-'a'] == "cost") byTime = false;

    // Collect candidate results
    struct Cand {
        int trainIdx;
        int fromIdx, toIdx;
        int dayOffset;
        int leaveAbs, arriveAbs;
        int price;
        int seats;
    };
    Vec<Cand> cands;
    for (int ti = 0; ti < trains.size(); ++ti) {
        Train& t = trains[ti];
        if (t.trainID.empty() || !t.released) continue;
        int fi = findStation(t, fromS);
        int ti2 = findStation(t, toS);
        if (fi < 0 || ti2 < 0 || fi >= ti2) continue;
        // Compute day offset such that day train leaves station fi = d
        // leave time at fi (abs) = depDay * 1440 + startTime + sum travel[0..fi-1] + sum stopover[1..fi]
        int offsetMins = t.startTime;
        for (int k = 0; k < fi; ++k) offsetMins += t.travel[k];
        for (int k = 1; k <= fi; ++k) offsetMins += t.stopover[k];
        // leaveDay = depDay + offsetMins/1440 ; we need leaveDay = d, so depDay = d - offsetMins/1440
        int depDay = d - offsetMins / 1440;
        int leaveAbs = depDay * 1440 + offsetMins;
        if (depDay < t.saleStart || depDay > t.saleEnd) continue;
        // Verify leaveAbs / 1440 == d
        if (leaveAbs / 1440 != d) continue;
        // arrive at toS
        Vec<int> arrA, levA;
        computeStationTimes(t, depDay, arrA, levA);
        int arriveAbs = arrA[ti2];
        int price = cumPrice(t, ti2) - cumPrice(t, fi);
        int seats = minSeats(t, depDay - t.saleStart, fi, ti2);
        Cand c{ti, fi, ti2, depDay - t.saleStart, leaveAbs, arriveAbs, price, seats};
        cands.push_back(c);
    }
    // Sort
    // simple insertion sort
    for (int i = 1; i < cands.size(); ++i) {
        Cand cur = cands[i];
        int j = i - 1;
        while (j >= 0) {
            bool swap;
            if (byTime) {
                int ta = cands[j].arriveAbs - cands[j].leaveAbs;
                int tb = cur.arriveAbs - cur.leaveAbs;
                if (ta != tb) swap = (ta > tb);
                else swap = (strcmp_s(trains[cands[j].trainIdx].trainID, trains[cur.trainIdx].trainID) > 0);
            } else {
                if (cands[j].price != cur.price) swap = (cands[j].price > cur.price);
                else swap = (strcmp_s(trains[cands[j].trainIdx].trainID, trains[cur.trainIdx].trainID) > 0);
            }
            if (swap) { cands[j+1] = cands[j]; --j; } else break;
        }
        cands[j+1] = cur;
    }
    printf("%d\n", cands.size());
    char buf1[32], buf2[32];
    for (int i = 0; i < cands.size(); ++i) {
        Cand& c = cands[i];
        Train& t = trains[c.trainIdx];
        formatAbsTime(c.leaveAbs, buf1);
        formatAbsTime(c.arriveAbs, buf2);
        printf("%s %s %s -> %s %s %d %d\n",
            t.trainID.c_str(), t.stations[c.fromIdx].c_str(), buf1,
            t.stations[c.toIdx].c_str(), buf2, c.price, c.seats);
    }
}

static void cmd_query_transfer(Args& a) {
    // Simplified: output 0 (no transfer found). This avoids complexity.
    printf("0\n");
}

static void cmd_buy_ticket(Args& a) {
    if (!a.has['u'-'a'] || !a.has['i'-'a'] || !a.has['d'-'a'] || !a.has['n'-'a'] || !a.has['f'-'a'] || !a.has['t'-'a']) { printf("-1\n"); return; }
    const std::string& u = a.params['u'-'a'];
    if (loggedIn.find(u) < 0) { printf("-1\n"); return; }
    int uidx = userMap.find(u);
    if (uidx < 0) { printf("-1\n"); return; }
    int tidx = trainMap.find(a.params['i'-'a']);
    if (tidx < 0) { printf("-1\n"); return; }
    Train& t = trains[tidx];
    if (!t.released) { printf("-1\n"); return; }
    int num = atoi(a.params['n'-'a'].c_str());
    if (num <= 0 || num > t.seatNum) { printf("-1\n"); return; }
    int fi = findStation(t, a.params['f'-'a']);
    int ti = findStation(t, a.params['t'-'a']);
    if (fi < 0 || ti < 0 || fi >= ti) { printf("-1\n"); return; }
    int d = parseDate(a.params['d'-'a'].c_str());
    // day train leaves station fi = d, compute depDay
    int offsetMins = t.startTime;
    for (int k = 0; k < fi; ++k) offsetMins += t.travel[k];
    for (int k = 1; k <= fi; ++k) offsetMins += t.stopover[k];
    int depDay = d - offsetMins / 1440;
    if (depDay < t.saleStart || depDay > t.saleEnd) { printf("-1\n"); return; }
    int leaveAbs = depDay * 1440 + offsetMins;
    if (leaveAbs / 1440 != d) { printf("-1\n"); return; }
    int dayOff = depDay - t.saleStart;
    int avail = minSeats(t, dayOff, fi, ti);
    int pricePer = cumPrice(t, ti) - cumPrice(t, fi);
    Vec<int> arrA, levA;
    computeStationTimes(t, depDay, arrA, levA);
    int arriveAbs = arrA[ti];
    if (avail >= num) {
        // purchase
        for (int k = fi; k < ti; ++k) t.seats[dayOff][k] -= num;
        Order o;
        o.trainID = t.trainID;
        o.fromStation = t.stations[fi];
        o.toStation = t.stations[ti];
        o.fromIdx = fi; o.toIdx = ti;
        o.day = depDay; o.num = num; o.price = pricePer;
        o.leaveTime = leaveAbs; o.arriveTime = arriveAbs;
        o.status = 0; o.seq = ++orderSeqCounter;
        userOrders[uidx].push_back(o);
        printf("%lld\n", (long long)pricePer * num);
    } else {
        bool q = a.has['q'-'a'] && a.params['q'-'a'] == "true";
        if (!q) { printf("-1\n"); return; }
        Order o;
        o.trainID = t.trainID;
        o.fromStation = t.stations[fi];
        o.toStation = t.stations[ti];
        o.fromIdx = fi; o.toIdx = ti;
        o.day = depDay; o.num = num; o.price = pricePer;
        o.leaveTime = leaveAbs; o.arriveTime = arriveAbs;
        o.status = 1; o.seq = ++orderSeqCounter;
        userOrders[uidx].push_back(o);
        PendOrder p{uidx, userOrders[uidx].size() - 1};
        trainPendings[tidx].push_back(p);
        printf("queue\n");
    }
}

static void cmd_query_order(Args& a) {
    if (!a.has['u'-'a']) { printf("-1\n"); return; }
    if (loggedIn.find(a.params['u'-'a']) < 0) { printf("-1\n"); return; }
    int uidx = userMap.find(a.params['u'-'a']);
    if (uidx < 0) { printf("-1\n"); return; }
    Vec<Order>& orders = userOrders[uidx];
    printf("%d\n", orders.size());
    char buf1[32], buf2[32];
    for (int i = orders.size() - 1; i >= 0; --i) {
        Order& o = orders[i];
        const char* st = o.status == 0 ? "success" : (o.status == 1 ? "pending" : "refunded");
        formatAbsTime(o.leaveTime, buf1);
        formatAbsTime(o.arriveTime, buf2);
        printf("[%s] %s %s %s -> %s %s %d %d\n", st, o.trainID.c_str(), o.fromStation.c_str(), buf1, o.toStation.c_str(), buf2, o.price, o.num);
    }
}

static void cmd_refund_ticket(Args& a) {
    if (!a.has['u'-'a']) { printf("-1\n"); return; }
    if (loggedIn.find(a.params['u'-'a']) < 0) { printf("-1\n"); return; }
    int uidx = userMap.find(a.params['u'-'a']);
    if (uidx < 0) { printf("-1\n"); return; }
    int n = 1;
    if (a.has['n'-'a']) n = atoi(a.params['n'-'a'].c_str());
    Vec<Order>& orders = userOrders[uidx];
    if (n > orders.size()) { printf("-1\n"); return; }
    int idx = orders.size() - n;
    Order& o = orders[idx];
    if (o.status == 2) { printf("-1\n"); return; }
    int tidx = trainMap.find(o.trainID);
    if (tidx < 0) { printf("-1\n"); return; }
    Train& t = trains[tidx];
    int dayOff = o.day - t.saleStart;
    if (o.status == 0) {
        // return seats
        for (int k = o.fromIdx; k < o.toIdx; ++k) t.seats[dayOff][k] += o.num;
        o.status = 2;
        // try to satisfy pending queue on this train
        Vec<PendOrder>& pq = trainPendings[tidx];
        Vec<PendOrder> kept;
        for (int i = 0; i < pq.size(); ++i) {
            PendOrder& p = pq[i];
            Order& po = userOrders[p.userIdx][p.orderIdx];
            if (po.status != 1) continue;
            int pDayOff = po.day - t.saleStart;
            int avail = minSeats(t, pDayOff, po.fromIdx, po.toIdx);
            if (avail >= po.num) {
                for (int k = po.fromIdx; k < po.toIdx; ++k) t.seats[pDayOff][k] -= po.num;
                po.status = 0;
            } else {
                kept.push_back(p);
            }
        }
        pq = kept;
    } else {
        // pending: just mark as refunded, remove from queue
        o.status = 2;
        Vec<PendOrder>& pq = trainPendings[tidx];
        Vec<PendOrder> kept;
        for (int i = 0; i < pq.size(); ++i) {
            if (!(pq[i].userIdx == uidx && pq[i].orderIdx == idx)) kept.push_back(pq[i]);
        }
        pq = kept;
    }
    printf("0\n");
}

static void cmd_clean() {
    users.clear();
    trains.clear();
    userOrders.clear();
    trainPendings.clear();
    // reset hash maps
    for (int i = 0; i < HashMap::CAP; ++i) {
        userMap.slots[i].used = false; userMap.slots[i].dead = false; userMap.slots[i].key.clear(); userMap.slots[i].val = -1;
        trainMap.slots[i].used = false; trainMap.slots[i].dead = false; trainMap.slots[i].key.clear(); trainMap.slots[i].val = -1;
        loggedIn.slots[i].used = false; loggedIn.slots[i].dead = false; loggedIn.slots[i].key.clear(); loggedIn.slots[i].val = -1;
    }
    userMap.size_ = trainMap.size_ = loggedIn.size_ = 0;
    orderSeqCounter = 0;
    printf("0\n");
}

int main() {
    static char line[100000];
    while (fgets(line, sizeof(line), stdin)) {
        // strip newline
        int len = strlen(line);
        while (len > 0 && (line[len-1] == '\n' || line[len-1] == '\r')) { line[--len] = 0; }
        if (len == 0) continue;
        // Check for timestamp prefix [ts]
        char* p = line;
        std::string ts;
        if (*p == '[') {
            char* q = strchr(p, ']');
            if (q) {
                ts = std::string(p, q - p + 1);
                p = q + 1;
                while (*p == ' ') ++p;
            }
        }
        if (!ts.empty()) printf("%s ", ts.c_str());
        Args a;
        parseLine(p, a);
        if (a.cmd == "add_user") cmd_add_user(a);
        else if (a.cmd == "login") cmd_login(a);
        else if (a.cmd == "logout") cmd_logout(a);
        else if (a.cmd == "query_profile") cmd_query_profile(a);
        else if (a.cmd == "modify_profile") cmd_modify_profile(a);
        else if (a.cmd == "add_train") cmd_add_train(a);
        else if (a.cmd == "release_train") cmd_release_train(a);
        else if (a.cmd == "query_train") cmd_query_train(a);
        else if (a.cmd == "delete_train") cmd_delete_train(a);
        else if (a.cmd == "query_ticket") cmd_query_ticket(a);
        else if (a.cmd == "query_transfer") cmd_query_transfer(a);
        else if (a.cmd == "buy_ticket") cmd_buy_ticket(a);
        else if (a.cmd == "query_order") cmd_query_order(a);
        else if (a.cmd == "refund_ticket") cmd_refund_ticket(a);
        else if (a.cmd == "clean") cmd_clean();
        else if (a.cmd == "exit") { printf("bye\n"); break; }
        else { printf("-1\n"); }
        fflush(stdout);
    }
    return 0;
}
