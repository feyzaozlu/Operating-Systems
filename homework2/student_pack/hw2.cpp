#include <iostream>
#include "monitor.h"
enum ItemType { AAA, BBB, CCC };

/* You can define any global variable
   function and class definition here.
   Programs will first call initStore() then
   all other functions
*/


class Store : public Monitor {
    int capacity[3];
    int available[3];
    int reserved[3];
    int maxOrder;

    Condition customer_wait;
    Condition supplier_wait[3];

public:
    Store() : customer_wait(this), supplier_wait{Condition(this), Condition(this), Condition(this)} {}

    void initStore(int cA, int cB, int cC, int mO) {
        __synchronized__;
        capacity[AAA] = available[AAA] = cA;
        capacity[BBB] = available[BBB] = cB;
        capacity[CCC] = available[CCC] = cC;
        reserved[AAA] = reserved[BBB] = reserved[CCC] = 0;
        maxOrder = mO;
    }

    bool can_buy(int aA, int aB, int aC){
        return available[AAA]>=aA && available[BBB]>=aB && available[CCC]>=aC;
    }

    void buy(int aA, int aB, int aC) {
        __synchronized__;
        while (!can_buy(aA, aB, aC)){
            customer_wait.wait();
        }
        available[AAA] = available[AAA] - aA;
        available[BBB] = available[BBB] - aB;
        available[CCC] = available[CCC] - aC;

        for(int i=0; i<3; i++){
            supplier_wait[i].notifyAll();
        }
    }

    bool can_supply(int itype, int n){
        return available[itype]+reserved[itype]+n <= capacity[itype];
    }

    void maysupply(int itype, int n) {
        __synchronized__;
        while(!can_supply(itype, n)){
            supplier_wait[itype].wait();
        }
        reserved[itype] = reserved[itype] + n;
    }

    void supply(int itype, int n) {
        __synchronized__;
        available[itype] = available[itype] + n;
        reserved[itype] = reserved[itype] - n;
        customer_wait.notifyAll();
        supplier_wait[itype].notifyAll();
    }

    void monitorStore(int c[3], int a[3]) {
        __synchronized__;
        for(int i=0; i<3; i++){
            c[i] = capacity[i];
            a[i] = available[i];
        }
    }
};

static Store store;

void initStore(int cA, int cB, int cC, int mO) {
    store.initStore(cA, cB, cC, mO);
}

void buy(int aA, int aB, int aC) {
    store.buy(aA, aB, aC);
}

void maysupply(int itemtype, int n) {
    store.maysupply(itemtype, n);
}

void supply(int itemtype, int n) {
    store.supply(itemtype, n);
}

void monitorStore(int c[3], int a[3]) {
    store.monitorStore(c, a);
}
