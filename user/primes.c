#include "kernel/types.h"
#include "kernel/stat.h"
#include "user/user.h"

void
sieve(int p[2])
{
    int prime;
    int num;

    close(p[1]);

    if(read(p[0], &prime, sizeof(prime)) == 0){
        close(p[0]);
        exit(0);
    }

    printf("prime %d\n", prime);

    int next[2];
    pipe(next);

    int pid = fork();

    if(pid < 0){
        fprintf(2, "fork failed\n");
        exit(1);
    }

    if(pid == 0){
        close(p[0]);

        sieve(next);

        exit(0);
    } else {
        close(next[0]);

        while(read(p[0], &num, sizeof(num)) != 0){
            if(num % prime != 0){
                write(next[1], &num, sizeof(num));
            }
        }

        close(p[0]);
        close(next[1]);

        wait(0);

        exit(0);
    }
}

int
main(int argc, char *argv[])
{
    int p[2];

    pipe(p);

    int pid = fork();

    if(pid < 0){
        fprintf(2, "fork failed\n");
        exit(1);
    }

    if(pid == 0){
        sieve(p);
        exit(0);
    } else {
        close(p[0]);

        for(int i = 2; i <= 35; i++){
            write(p[1], &i, sizeof(i));
        }

        close(p[1]);

        wait(0);

        exit(0);
    }
}
