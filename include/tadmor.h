#ifndef TADMOR_H
#define TADMOR_H

#include <stdint.h>

typedef struct {
    int list; //-l
    int times; //-x
    int stdout; //-o  
    int stderr; //-e
    int terminate, //-q
    int ifcmd; //-i
    uint64_t taskid;
    uint64_t id1;    
    uint64_t id2;     
    uint64_t id3;      
    char *pipes_dir;
}options;

options parse_args(int argc, char **argv);

#endif