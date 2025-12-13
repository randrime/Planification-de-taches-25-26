#include "../include/util.h"
#include <ctype.h>
#include <string.h>
#include <util.h>
#include <time.h>
#include <unistd.h>
#include <stdlib.h>
#include <fcntl.h>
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
    printf("%d %d %d\n", task->timing.minutes, task->timing.hours, task->timing.daysofweek);
    printf("%d %d %d\n", current_time->tm_min, current_time->tm_hour, current_time->tm_wday);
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