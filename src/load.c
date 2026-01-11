#define _DEFAULT_SOURCE
#define _POSIX_C_SOURCE 200809L
#include <sys/socket.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <arpa/inet.h>
#include <stdbool.h>
#include <endian.h>
#include "../include/util.h"
#include <dirent.h>
#include <errno.h>

/// @brief Nombre maximum de tâches que le système peut gérer. (1024)
#define MAX_TASKS 1024


/** @brief Tableau stockant toutes les tâches chargées. Limité par #MAX_TASKS. */
task_type tasks[MAX_TASKS];
/** @brief Compteur du nombre de tâches actuellement chargées dans le tableau #tasks. */
size_t tasks_count=0;

int load_timing(const char *path, timing_type *t) {
    int fd = open(path, O_RDONLY);
    if(fd < 0) return -1;
    uint64_t min;
    uint32_t hrs;
    uint8_t days;
    if(read(fd, &min, 8) != 8) { close(fd); return -1; }
    if(read(fd, &hrs, 4) != 4) { close(fd); return -1; }
    if(read(fd, &days, 1) != 1) { close(fd); return -1; }
    close(fd);
    t->minutes = be64toh(min);
    t->hours = be32toh(hrs);
    t->daysofweek = days;
    return 0;
}

/**
 * @brief Lit une chaîne de caractères à partir d'un descripteur de fichier.
 * * Lit d'abord une longueur de 4 octets (big-endian), puis alloue de la mémoire 
 * pour la chaîne et lit les octets correspondants. Ajoute un caractère nul ('\0') à la fin.
 *
 * @param fd Le descripteur de fichier ouvert d'où lire.
 * @param out_len Pointeur vers uint32_t pour stocker la longueur de la chaîne lue (peut être NULL).
 * @return char* Pointeur vers la chaîne de caractères allouée. Retourne NULL en cas d'erreur de lecture, 
 * d'allocation, ou si la longueur lue est zéro.
 */
char *load_string(int fd, uint32_t *out_len) {
    uint32_t len_be;
    if(read(fd, &len_be, 4) != 4) return NULL;
    uint32_t len = be32toh(len_be);
    if(len == 0) return NULL;
    char *buf = malloc(len + 1);
    if(!buf) return NULL;
    if(read(fd, buf, len) != (ssize_t)len) {
        free(buf);
        return NULL;
    }
    buf[len] = '\0';
    if(out_len) *out_len = len;
    return buf;
}

/**
 * @brief Lit la liste d'arguments (argv) pour une commande simple (TYPE_SI) depuis un descripteur de fichier.
 * * Lit le nombre d'arguments (argc) suivi de chaque argument sous forme de chaîne (via load_string).
 * * @param fd Le descripteur de fichier ouvert d'où lire les arguments.
 * @param cmd Pointeur vers la structure command où stocker argv et argc.
 * @return int Retourne 0 en cas de succès, -1 en cas d'échec (lecture, allocation ou argc < 1).
 */
int load_args(int fd, command_type *cmd) {
    uint32_t argc_be;
    if(read(fd, &argc_be, 4) != 4) return -1;
    cmd->argc = be32toh(argc_be);
    if(cmd->argc < 1) return -1;
    cmd->argv = malloc(sizeof(char*) * (cmd->argc +1)); // +1 pour le NULL final
    if(!cmd->argv) return -1;
    for(uint32_t i = 0; i < cmd->argc; i++) {
        uint32_t len;
        char *s = load_string(fd, &len);
        if(!s){
            for(uint32_t j = 0; j < i; j++) {
                free(cmd->argv[j]);
            }
            free(cmd->argv);
            return -1;
        }
        cmd->argv[i] = s;
    }
    cmd->argv[cmd->argc] = NULL; //NULL final pour execvp
    return 0;
}

/**
 * @brief Ouvre un fichier et charge la liste d'arguments pour une commande.
 * * C'est un wrapper autour de load_args qui gère l'ouverture et la fermeture du fichier.
 * * @param path Le chemin du fichier à lire.
 * @param cmd Pointeur vers la structure command à remplir.
 * @return int Retourne 0 en cas de succès, -1 en cas d'échec.
 */
int load_argv(const char *path, command_type *cmd){
    int fd=open(path, O_RDONLY);
    if (fd<0)return -1;

    int ret=load_args(fd, cmd);
    close(fd);
    return ret;
}

/**
 * @brief Charge une commande, simple (SI) ou séquence (SQ), depuis un répertoire.
 *
 * Lit le type de commande depuis le fichier 'type'. Si c'est un TYPE_SI, charge 'argv'. 
 * Si c'est un TYPE_SQ, lit les sous-commandes récursivement depuis les sous-répertoires numériques.
 * * @param dirpath Le chemin du répertoire de la commande (ex: 'tasks/123/cmd').
 * @param cmd Pointeur vers la structure #command à remplir.
 * @return int Retourne 0 en cas de succès, -1 en cas d'erreur de lecture ou de format.
 */
int load_command(const char *dirpath, command_type *cmd) {
    char path[512];

    snprintf(path,sizeof(path),"%s/type",dirpath);
    uint16_t type;

    if (read_uint16_be(path, &type)<0) return -1;

    cmd->type = type;
    cmd->argv = NULL;
    cmd->sous_commandes = NULL;
    cmd->argc = 0;

    if (cmd->type == TYPE_SI) {
        // Commande simple
        snprintf(path,sizeof(path),"%s/argv",dirpath);
        return load_argv(path, cmd);
    }

    else if (cmd->type == TYPE_SQ) {
        DIR *d=opendir(dirpath);
        if(!d) return -1;
        
        struct dirent *ent;
        size_t count=0;
        char **names = NULL ; //tableau pour stocker les noms des sous-répertoires numériques 

        //On parcourt le répertoire pour mettre les noms des sous-répertoires dans le tableau et les compter
        while ((ent = readdir(d)) != NULL) {
            if (is_number(ent->d_name)) {
                names = realloc(names, sizeof(char*) * (count + 1));
                names[count] = strdup(ent->d_name); //copie du nom 
                count++;

            }
        }

        cmd->argc = count;
        cmd->sous_commandes = calloc(count, sizeof(command_type));

        //On trie les noms dans l'ordre croissant
        qsort(names, count, sizeof(char*), comparer_string);
        
        //On charge chaque sous-commande en utilisant les noms triés
        for (size_t i = 0; i < count; i++) {
            char path[200];
            snprintf(path, sizeof(path), "%s/%s", dirpath, names[i]);
            if(load_command(path, &cmd->sous_commandes[i])<0){
                closedir(d);
                return -1; 
            }
            free(names[i]); //Libération de la mémoire du nom après utilisation
        }
        free(names); //Libération du tableau des noms
        closedir(d);
        return 0;
    }
    return -1;
}

/**
 * @brief Ajoute une tâche à la liste statique des tâches chargées.
 * * Copie la tâche fournie dans le tableau global #tasks si l'espace le permet. Alloue 
 * dynamiquement de la mémoire pour le chemin des codes de sortie si spécifié.
 * * @param t Pointeur vers la tâche constante à copier et ajouter.
 */
void add_task(const task_type *t){
    if (tasks_count >=MAX_TASKS){
        fprintf(stderr,"Erreur:tableau de tâches plein \n");
        return;
    }
    tasks[tasks_count]=*t;
    if(t->times_exitcodes_path){
        tasks[tasks_count].times_exitcodes_path=strdup((t->times_exitcodes_path));
    }
    tasks_count++;
}

/**
 * @brief Charge une tâche complète (timing, commande et chemin des logs) en utilisant son ID.
 * * La tâche est chargée à partir d'une structure de répertoires standard ("tasks/<id>/...").
 * * @param id L'identifiant unique de la tâche à charger.
 * @param task Pointeur vers la structure task à remplir.
 * @return int Retourne 0 en cas de succès, -1 en cas d'erreur lors du chargement des composants.
 */
int load_task(uint64_t id, task_type *task) {
    char path[256];
    task->id = id;

    snprintf(path, sizeof(path), "tasks/%lu/timing", id);
    if(load_timing(path, &task->timing) < 0) return -1;

    snprintf(path, sizeof(path), "tasks/%lu/cmd", id);
    if(load_command(path, &task->cmd) < 0) { return -1; }

    snprintf(path, sizeof(path), "tasks/%lu/times-exitcodes", id);
    task->times_exitcodes_path = strdup(path);

    return task->times_exitcodes_path ? 0 : -1;
}

/**
 * @brief Charge toutes les tâches planifiées depuis le répertoire "tasks/".
 * * Parcourt les sous-répertoires numériques dans "tasks/" (chaque nom de répertoire est l'ID de la tâche), 
 * charge chaque tâche valide et l'ajoute au tableau statique #tasks.
 * * @return int Retourne 0 en cas de succès, -1 si le répertoire "tasks" ne peut pas être ouvert.
 */
int load_all_tasks(void){
    printf("loadalltasks\n");
    DIR *d = opendir("tasks");
    if (!d) return -1;

    struct dirent *ent;

    while ((ent = readdir(d)) != NULL) {
        if (!is_number(ent->d_name)){continue;}

        uint64_t id = strtoull(ent->d_name, NULL, 10);

        task_type t;
        if (load_task(id, &t) == 0) add_task(&t);
    }


    closedir(d);
    return 0;
}

/**
 * @brief Affiche une séquence d'octets en n'affichant que les caractères ASCII imprimables.
 * * Remplace les caractères non imprimables par un point ('.') pour une visualisation de débogage.
 * * @param buf Pointeur vers le buffer d'octets à afficher.
 * @param len La longueur du buffer.
 */
void print_bytes(const char *buf, uint32_t len) {
    for(uint32_t i = 0; i < len; i++) {
        unsigned char c = buf[i];
        if(c >= 32 && c <= 126)
            printf("%c", c);
        else
            printf(".");
    }
}

/**
 * @brief Affiche récursivement les détails d'une structure command.
 * * Gère l'affichage des commandes simples (SI) et des séquences (SQ) avec indentation.
 * * @param cmd Pointeur vers la structure command à afficher.
 * @param depth Le niveau d'indentation (profondeur) actuel pour l'affichage des sous-commandes.
 */
void print_command(const command_type *cmd, int depth) {
    for(int i = 0; i < depth; i++) printf("  ");
    if(cmd->type == TYPE_SI) {
        printf("SI ");
        for(uint32_t i = 0; i < cmd->argc; i++) {
            printf("[");
            print_bytes(cmd->argv[i], strlen(cmd->argv[i]));
            printf("] ");
        }
        printf("\n");
    } else if(cmd->type == TYPE_SQ) {
        printf("SQ (%u subcommands)\n", cmd->argc);
        for(uint32_t i = 0; i < cmd->argc; i++)
            print_command(&cmd->sous_commandes[i], depth + 1);
    } else {
        printf("Erreur\n");
    }
}

/**
 * @brief Affiche les détails complets d'une tâche.
 * * Inclut l'ID, le timing et la commande associée (qui est imprimée récursivement).
 * * @param t Pointeur vers la structure task à afficher.
 */
void print_task(const task_type *t) {
    printf("TASK %lu\n", t->id);
    printf("  Timing:\n");
    printf("    minutes: %lu\n", t->timing.minutes);
    printf("    hours:   %u\n", t->timing.hours);
    printf("    days:    %u\n", t->timing.daysofweek);
    printf("  Command:\n");
    print_command(&t->cmd, 1);
    printf("  times-exitcodes path: %s\n", t->times_exitcodes_path);
}