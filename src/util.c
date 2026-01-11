#include "../include/util.h"
#include <ctype.h>
#include <string.h>
#include <communication.h>
#include <time.h>
#include <unistd.h>
#include <stdlib.h>
#include <fcntl.h>
#include <endian.h>
#include <stdio.h>

bool is_number(const char *s){
    if(!s || *s=='\0') return false;
    while(*s){
        if (*s < '0' || *s > '9') return false;
        ++s;
    }
    return true;
}

//renvoie 1 si la fonction doit s'exécuter maintenant, 0 sinon
int to_run_or_not_to_run(const task_type *task, const struct tm *current_time){
    //pour le  null timing on exécute toujours(opt n)
    if(task->timing.minutes == 0 &&
       task->timing.hours == 0 &&
       task->timing.daysofweek == 0){
        return 0;
    }

    //on se déplace au bit de la minute désirée pour voir s'il vaut 1, si oui ça veut dire que c'est la minute attendue
    if(((task->timing.minutes>>current_time->tm_min)&1)==0){
        return 0;
    }

    if(((task->timing.hours>>current_time->tm_hour)&1)==0){
        return 0;
    }

    if(((task->timing.daysofweek>>current_time->tm_wday)&1)==0){
        return 0;
    }

    return 1;
}

//fonction pour que le démon se relance à la minute suivante
void cooldown(void){
    time_t now = time(NULL);
    struct tm *t = localtime(&now);

    int next = 60-t->tm_sec; //les secondes nécessaires pour atteindre la prochaine minute

    if(next>0){
        sleep(next);
    }
}

//Fonction pour comparer deux chaînes de caractères représentant des nombres entiers(correspondant aux sous-répertoires)
int comparer_string (const void *string1, const void *string2){
    const char *s1 = *(const char **)string1; //Déréférencement pour obtenir les chaînes
    const char *s2 = *(const char **)string2;
    int n1 = atoi(s1); //Conversion en entier
    int n2 = atoi(s2);
    return (n1 - n2); //Comparaison des entiers
}

/**
 * @brief 
 *  Cette fonction ouvre le fichier spécifié, lit exactement 2 octets, 
 * @param path Le chemin du fichier à lire.
 * @param out Pointeur vers le uint16_t où stocker la valeur lue et convertie.
 * @return int  Retourne 0 en cas de succès, ou -1 en cas d'échec (échec de l'ouverture du fichier ou de la lecture). 
 */
int read_uint16_be(const char *path, uint16_t *out){
    int fd = open(path, O_RDONLY);
    if(fd<0) return -1;

    uint16_t tmp;
    if(read(fd, &tmp,2)!=2){
        close(fd);
        return -1;
    }
    close(fd);

    *out= be16toh(tmp);
    return 0;
}

// tasks_list *create_tasks_list(void){
//     tasks_list *list = malloc(sizeof(tasks_list));

//     if(list == NULL){
//         return NULL;
//     }

//     list->head = NULL;
//     list->count = 0;

//     return list;
// }

// void free_tasks_list(tasks_list *list){
//     if(list == NULL){
//         return;
//     }

//     task_el *current = list->head;
//     while(current){
//         task_el *next = current->next;
//         free(current);
//         current = next;
//     }

//     free(list);
// }

// task_type *add_tasks_list(tasks_list *list, task_type *task){
//     if(list ==NULL || task == NULL){
//         return NULL;
//     }
    
//     task_el *element = malloc(sizeof(task_el));

//     if(element == NULL){
//         return NULL;
//     }
    
//     element->task = task;
//     element->next = list->head;
//     list->head = element;
//     list->count++;

//     return task;
// }
void print_timing_value(uint64_t map, int max_val){
    uint64_t full_mask = 0;
    for(int i=0; i<max_val; i++){
        full_mask |= (1ULL << i);
    }
    
    if((map & full_mask) == full_mask){
        printf("*");
        return;
    }
    
    if((map & full_mask) == 0){
        printf("-");
        return;
    }

    int first = 1;
    int start = -1;
    
    for(int i = 0; i <= max_val; i++){
        int is_set = (i<max_val) && (map&(1ULL << i));
        
        if(is_set){
            if (start == -1) start = i;
        }else{
            if(start != -1){
                int end = i - 1;
                if(!first) printf(",");
                if(start == end) printf("%d", start);
                else printf("%d-%d", start, end);
                first = 0;
                start = -1;
            }
        }
    }
}

void read_print_cmd(int fd, uint16_t type, uint32_t argc) {
    if(type == 0x5349){ //SIMPLE
        for(uint32_t i=0; i<argc; i++){
            uint32_t len_be;
            if(read_all(fd, &len_be, 4) != 4){
                perror("read len");
                exit(EXIT_FAILURE);
            }
            uint32_t len = be32toh(len_be);
            char *arg = malloc(len+1);
            if(!arg){
                perror("malloc");
                exit(EXIT_FAILURE);
            }
            if(read_all(fd, arg, len) != len){ 
                perror("read arg"); 
                free(arg); 
                exit(EXIT_FAILURE); 
            }
            arg[len] = '\0';
            //printf("%s", arg);
            write(STDOUT_FILENO, arg, len);
            free(arg);
            if(i < argc-1) printf(" ");
        }
    }else if(type == 0x5351){ //SEQUENCE
        printf("( ");
        for(uint32_t i=0; i<argc; i++){
            uint16_t st; uint32_t sc;
            if(read_all(fd, &st, 2) != 2){
                perror("read type");
                exit(EXIT_FAILURE);
            }
            st = be16toh(st);
            if(read_all(fd, &sc, 4) != 4){
                perror("read count");
                exit(EXIT_FAILURE);
            }
            sc = be32toh(sc);
            read_print_cmd(fd, st, sc);
            if(i < argc-1) printf(" ; ");
        }
        printf(" )");
    }
}
