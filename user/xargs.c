#include "kernel/types.h"
#include "kernel/stat.h"
#include "kernel/param.h"
#include "user/user.h"

void
run(char **args)
{
    int pid = fork();

    if(pid < 0){
        fprintf(2, "xargs: fork failed\n");
        exit(1);
    }

    if(pid == 0){
        exec(args[0], args);
        fprintf(2, "xargs: exec failed\n");
        exit(1);
    }

    wait(0);
}

int
main(int argc, char *argv[])
{
    char buf[512];
    char *args[MAXARG];

    int base;
    int n;
    int i;
    char c;

    if(argc < 2){
        fprintf(2, "usage: xargs command\n");
        exit(1);
    }

    // 保存 xargs 后面原本的命令及参数
    for(i = 1; i < argc; i++){
        args[i - 1] = argv[i];
    }

    base = argc - 1;
    n = 0;
    int argn = base;
    int inword = 0;

    while(read(0, &c, 1) == 1){

        if(c == ' ' || c == '\n'){

            if(inword){
                buf[n++] = 0;
                inword = 0;
            }

            if(c == '\n'){
                args[argn] = 0;

                if(argn > base)
                    run(args);

                argn = base;
                n = 0;
            }

        } else {

            if(!inword){
                if(argn >= MAXARG - 1){
                    fprintf(2, "xargs: too many arguments\n");
                    exit(1);
                }

                args[argn++] = &buf[n];
                inword = 1;
            }

            if(n >= sizeof(buf) - 1){
                fprintf(2, "xargs: input too long\n");
                exit(1);
            }

            buf[n++] = c;
        }
    }

    // 如果最后一行没有换行符
    if(inword){
        buf[n++] = 0;
    }

    if(argn > base){
        args[argn] = 0;
        run(args);
    }

    exit(0);
}
