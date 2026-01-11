#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <signal.h>
#include <errno.h>
#include <inttypes.h>


#include <communication.h>
#include <request.h>
#include <util.h>

int stop = 0;

void terminate_handler(int sig){
	(void)sig;
	stop = 1;
}

void create_dir(const char *path){
    char tmp[1024];
    char *p = NULL;
    
    snprintf(tmp, sizeof(tmp), "%s", path);
    size_t len = strlen(tmp);
    
    if(tmp[len - 1] =='/'){ //on le retire s'il existe
        tmp[len - 1] = 0;
    }

    //creer chaque niveau du chemin
    for(p = tmp + 1; *p;p++){
        if (*p == '/'){
            *p = 0;
            mkdir(tmp, 0755);
            *p = '/';
        }
    }
    mkdir(tmp, 0755);
}

//creation tube avec droits lecture et écriture
int create_pipe(const char *path){
    unlink(path); //supp si le fichier existe deja
    
    if(mkfifo(path, 0644)<0){
        perror("mkfifo");
        return -1;
    }
    
    return 0;
}

//ouverture tubes avces flags
int open_pipe(const char *path, int flags){
    struct stat st;

    //tube existe pas
    if(stat(path, &st) ==-1){
        return -1;
    }
    
    return open(path, flags);
}

//creation repo + tubes + ouverture tubes
communication_pipes *init_pipes(char *pipes_dir){    
    communication_pipes *p = malloc(sizeof(*p) * strlen(pipes_dir +1 ));
    if (p==NULL){
        perror("malloc");
        return NULL;
    }
    //pas encoire ouvert
    p->request_fd =-1;
    p->reply_fd =-1;
    p->pipes =strdup(pipes_dir);
    if(!p->pipes){
        perror("strdup");
        free(p);
        return NULL;
    }

    create_dir(pipes_dir);
    
    //creation chemins
    char request_path[512];
    char reply_path[512];
    snprintf(request_path, sizeof(request_path), "%s/%s", pipes_dir, REQUEST);
    snprintf(reply_path, sizeof(reply_path), "%s/%s", pipes_dir, REPLY);

    
    ///creation tubes
    if(create_pipe(request_path) < 0||create_pipe(reply_path) < 0){
        perror("mkfifo");
        free(p);
        return NULL;
    }

    //ouverture tube de requêtes en RDONLY et NONBLOCK
    p->request_fd = open_pipe(request_path,O_RDONLY | O_NONBLOCK);
    if(p->request_fd < 0){
        perror("open request fifo");
        unlink(request_path);
        unlink(reply_path); 
        free_pipes(p);
        return NULL;
    }

    //ouverture tube de réponses en RDWR et NONBLOCK
    p->reply_fd = open_pipe(reply_path,O_WRONLY);
    if(p->reply_fd < 0){
        perror("open reply fifo");
        unlink(request_path);
        unlink(reply_path); 
        free_pipes(p);
        return NULL;
    }
    
    return p;
}

void free_pipes(communication_pipes *pipes) {
    if(pipes == NULL){
    	return;
    }

//on ferme les descripteurs s'ils sont ouverts
    if(pipes->request_fd !=-1){
    	close(pipes->request_fd);
    }

    if(pipes->reply_fd != -1){
    	close(pipes->reply_fd);
    }
    
    //chemins pour supprimer
    char request_path[256];
    char reply_path[256];
    snprintf(request_path, sizeof(request_path), "%s/%s", pipes->pipes, REQUEST);
    snprintf(reply_path, sizeof(reply_path), "%s/%s", pipes->pipes, REPLY);
    
    //supprimer fichiers des tubes
    unlink(request_path);
    unlink(reply_path);
    
    free(pipes->pipes);
    free(pipes);
}

//arrêt du démon quand avec ctrl
void signal_handlers(void){
    struct sigaction action;

    memset(&action, 0, sizeof(action));
    action.sa_handler = terminate_handler;
    sigaction(SIGINT, &action, NULL);
    sigaction(SIGTERM, &action, NULL);
}

//fonction pour lecture requête depuis le tube de requêtes envoyée par tadmor
int read_request(communication_pipes *pipes, request_t *request){
    if(!pipes) return -1;

    uint16_t opcode_be ; 

    ssize_t r = read_all(pipes->request_fd, &opcode_be, sizeof(opcode_be)); 
    printf("[debug] r=%zd, opcode_be=0x%04x\n", r, opcode_be);

    // if(r == 0){ //le client a fermé le pipe
    //     return 0 ; 
    // }

    if(r < 0){
        if(errno == EAGAIN || errno == EWOULDBLOCK){
            return 0 ; //pas de données à lire
        }else{
            perror("erreur lors de la lecture de l'opcode\n");
            return -1; 
        }
    }
        

    if(r != sizeof(opcode_be)){
        fprintf (stderr, "erreur : lecture incomplète de l'opcode\n");
        return -1; 
    }

    //conversion en little-endian
    request->opcode = be16toh(opcode_be);
    request->task_id = 0 ; 

    if(request->opcode == 0x5458 /*TX*/ || request->opcode == 0x534f /*SO*/ || request->opcode == 0x5345 /*SE*/ || request->opcode == 0x524D /*RM*/){
        uint64_t task_id_be;
        ssize_t r2 = read_all(pipes->request_fd, &task_id_be, sizeof(task_id_be));

        if(r2 < 0){
            if(errno == EAGAIN || errno == EWOULDBLOCK){
                return 0 ; 
            }else{
                perror("erreur lors de la lecture du task_id\n");
                return -1; 
            }
        }

        if(r2 != sizeof(task_id_be)){
            fprintf (stderr, "erreur : lecture incomplète du task_id\n");
            return -1; 
        }

        //conversion en little-endian
        request->task_id = be64toh(task_id_be);
        //fprintf(stderr, "[daemon] opcode=0x%04x task_id=%" PRIu64 "\n", request->opcode, request->task_id);
    }
    return 1 ; //lecture réussie
}

//ecriture et lecture complète pour contourner le pb avec id
ssize_t read_all(int fd, void *buf, size_t len){
    uint8_t *p=buf;
    size_t left=len;
    
    while(left > 0){ //tant qu'on a pas tout lu
        ssize_t w = read(fd, p, left);
        if(w<0){
            if(errno == EINTR) continue; //si on est interrompu par un signal
            if(errno == EAGAIN || errno == EWOULDBLOCK){
                usleep(1000); //on attend 1ms au leu d'echouer direct
                continue;
            }
            return -1;
        }
        if(w==0) break; //fin de fichier

        p+=w;
        left -=(size_t)w;
    }
    return (size_t)(len - left); //nb d'octets lus (len - left car left est le nb d'octets restants à lire)
}

ssize_t write_all(int fd, const void *buf, size_t len){
    const uint8_t *p=buf;
    size_t left=len;
    while(left > 0){ //tant qu'on a pas tout écrit
        ssize_t w=write(fd, p, left);
        if(w<0){
            if(errno ==EINTR) continue;
            return -1;
        }
        if(w==0) break; //rien d'écrit
        p+=w;
        if (w==0) return -1;
        left -=(size_t)w;
    }
    return (ssize_t)len;
}

//fonction pour envoyer une réponse via le tube de réponses
int send_reply(communication_pipes *pipes, uint16_t anstype, void *data, size_t data_len){
    if(!pipes) return -1;
    
    //convertir anstype en big-endian
    uint16_t anstype_be = htobe16(anstype);
    //uint32_t len_be= htobe32((uint32_t)data_len);

    //envoyer anstype
    ssize_t w = write_all (pipes->reply_fd, &anstype_be, sizeof(anstype_be)); 
    //ssize_t l = write_all (pipes->reply_fd, &len_be, sizeof(len_be)); 
    
    if(w < 0){
        perror("erreur lors de l'écriture de l'anstype\n");
        close(pipes->reply_fd);
        pipes->reply_fd = -1;
        return -1;
    }
    
    if((size_t)w != sizeof(anstype_be)){
        fprintf (stderr, "erreur : écriture incomplète de l'anstype\n");
        close(pipes->reply_fd);
        pipes->reply_fd = -1;
        return -1;
    }

    // if((size_t)l !=sizeof(len_be)){
    //     fprintf (stderr, "erreur : écriture incomplète de la longueur\n");
    //     return -1;
    // }

    //envoyer les données si elles existent
    if(data != NULL && data_len > 0){
        ssize_t w2 = write_all (pipes->reply_fd, data, data_len); 
        
        if(w2 < 0){
            perror("erreur lors de l'écriture des données\n");
            close(pipes->reply_fd);
            pipes->reply_fd = -1;
            return -1;
        }
    }
    
    //close(pipes->reply_fd); //fermer le descripteur pour forcer l'envoi quand le client a fini de lire
    //pipes->reply_fd = -1; // -1 = on marque comme fermé

    
    return 0; //envoi réussi
}

void send_reply_with_length(communication_pipes *pipes, uint16_t anstype, void *data, size_t data_len) {
    if(!pipes) return;
    uint16_t anstype_be = htobe16(anstype);
    write_all(pipes->reply_fd, &anstype_be, 2);
    uint32_t len_be = htobe32(data_len);
    write_all(pipes->reply_fd, &len_be, 4);
    if(data && data_len > 0){
        write_all(pipes->reply_fd, data, data_len);
    }
    //close(pipes->reply_fd);
    //pipes->reply_fd = -1;
}

