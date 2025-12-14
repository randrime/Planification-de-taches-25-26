#include <stdio.h>   
#include <stdlib.h>
#include <stdint.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/wait.h>
#include <time.h>
#include <endian.h>
#include <string.h>
#include <errno.h>

#include "exec.h"
#include "types.h"


//Fonction pour écrire les logs après chaque exécution de tâche (log = temps + code de sortie)
void run_log (uint64_t task_id, uint16_t exitcode){ 
    char path[100]; 
    sprintf(path, "tasks/%lu/times-exitcodes", task_id);

    int fd = open(path, O_WRONLY | O_APPEND | O_CREAT, 0644);
    if(fd < 0){
        perror("Erreur lors de l'ouverture du fichier"); 
        return;
    }

    //Le temps actuel
    time_t current_time = time(NULL); 

    //Convertion en big-endian
    int64_t time_be = htobe64((int64_t)current_time);
    uint16_t exitcode_be = htobe16(exitcode);

    //Écriture dans le fichier
    write(fd, &time_be, sizeof(time_be)); // le temps 
    write(fd, &exitcode_be, sizeof(exitcode_be)); // le code de sortie

    close(fd); 
}

//Fonction pour exécuter une commande simple
uint16_t execute_simple_command(command_type *cmd, int fd_out, int fd_err){
    pid_t pid = fork(); //on crée un processus fils
    
    if(pid < 0){
        perror("Erreur lors du fork"); 
        return 0xFFFF ; // code d'erreur
    }
    
    //Processus fils
    if(pid == 0){
        //On redirige la sortie standard et la sortie d'erreur
        int fd = dup2(fd_out, STDOUT_FILENO);
        if(fd < 0){
            perror("Erreur lors de la redirection de la sortie standard");
            _exit(127); 
            

        }
        int fd2 = dup2(fd_err, STDERR_FILENO);
        if(fd2 < 0){
            perror("Erreur lors de la redirection de la sortie d'erreur");
            _exit(127);
            
        }
        //On exécute la commande
        execvp(cmd->argv[0], cmd->argv);

        //Si execvp échoue
        perror("Erreur lors de l'exécution de la commande");
        _exit(127);
        
    }

    //Processus père
    int status;
    waitpid(pid, &status, 0); //on attend la fin du processus fils
    
    if(WIFEXITED(status)){
        return (uint16_t)WEXITSTATUS(status); //on retourne le code de sortie
    } 

    return 0xFFFF ; 
}

//Fonction pour exécuter une commande (simple ou séquence)
uint16_t execute_command(command_type *cmd, int fd_out, int fd_err){
    //Commande simple
    if(cmd->type == TYPE_SI){
        return execute_simple_command(cmd, fd_out, fd_err);
    }

    //Séquence de commandes
    if(cmd->type == TYPE_SQ){
        uint16_t exitcode = 0; 
        for(int i=0 ; i<cmd->argc ; i++){ //on exécute par tour chaque sous-commande
            command_type *command = &cmd->sous_commandes[i];
            exitcode = execute_command(command, fd_out, fd_err);
            if(exitcode == 0xFFFF){ 
                return 0xFFFF ; //on arrête la séquence si une commande échoue
            }
        }
        return exitcode; //exitcode de la dernière sous-commande
    }

    return 0xFFFF ; 
}

//Fonction pour exécuter une tâche
uint16_t run_task(task_type *t){
    char path_out[100]; 
    char path_err[100]; 
    sprintf(path_out, "tasks/%lu/stdout", t->id); 
    sprintf(path_err, "tasks/%lu/stderr", t->id); 

    int fd_out = open(path_out, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if(fd_out < 0){
        perror("Erreur lors de l'ouverture du fichier stdout"); 
        return -1 ; 
    }

    int fd_err = open(path_err, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if(fd_err < 0){
        perror("Erreur lors de l'ouverture du fichier stderr"); 
        return -1 ;
    }

    uint16_t exitcode = execute_command(&t->cmd, fd_out, fd_err);
    run_log(t->id, exitcode); 
    close(fd_out);
    close(fd_err);

    return exitcode; 
}