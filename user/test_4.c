#include "kernel/types.h"
#include "user/user.h"
#define sleep pause
int
main()
{
    if(fork() == 0){
        for(volatile int i = 0; i < 1e10; i++)
        getsyscount();
    }else{
        fork();
        fork();
        fork();
        fork();
        for(volatile int i = 0; i < 1e10; i++)
        ;
    }
}