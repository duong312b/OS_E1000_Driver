#include "kernel/types.h"
#include "kernel/netinfo.h"
#include "user/user.h"

int
main(void)
{
    struct netinfo st;
    int i;

    if (netinfo(&st) < 0) {
        printf("netstat: cannot get network info\n");
        exit(1);
    }

    printf("===== NETWORK STATISTICS =====\n");
    printf("IP: %d.%d.%d.%d\n",
           st.ip & 255, (st.ip >> 8) & 255,
           (st.ip >> 16) & 255, (st.ip >> 24) & 255);

    printf("MAC: ");
    for (i = 0; i < 6; i++)
        printf("%x%s", st.mac[i], i == 5 ? "\n" : ":");

    printf("Sockets: %d\n", st.nsock);
    printf("RX ARP: %d\n", st.rx_arp);
    printf("RX IP: %d\n", st.rx_ip);
    printf("RX drop: %d\n", st.rx_drop);
    printf("RX overrun: %d\n", st.rx_overrun);
    printf("TX frames: %d\n", st.tx_frames);
    printf("TX errors: %d\n", st.tx_err);
    printf("UDP RX: %d\n", st.udp_rx);
    printf("UDP TX: %d\n", st.udp_tx);
    printf("UDP noport: %d\n", st.udp_noport);
    printf("UDP qfull: %d\n", st.udp_qfull);
    printf("UDP bad: %d\n", st.udp_bad);

    exit(0);
}
