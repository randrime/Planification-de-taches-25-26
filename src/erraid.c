#include <stdint.h>
#include <unistd.h>
#include <stdio.h>   
#include <stdlib.h>
#include <endian.h>
#include <fcntl.h>
#include <time.h>
#include <string.h>
#include <sys/stat.h>
#include <dirent.h>
#include <pwd.h>
#include <poll.h>


#include "request.h"
#include "util.h"
#include "exec.h"
#include "types.h"
#include <communication.h>

static communication_pipes *pipes = NULL;

char *default_dir(){
    static char path[256];
    const char *user = getenv("USER");
    
    if(user == NULL){
        struct passwd *pw = getpwuid(getuid());
        user =pw->pw_name;
    }
    
    snprintf(path, sizeof(path), "/tmp/%s/erraid/pipes", user);
    return path;
}

struct command2* read_command(uint64_t task_id){
	char path_type[256];
	char path_argv[1024];

	int fd_type;
	int fd_argc;

	uint16_t type;
    uint32_t argc;
    struct command2 *cmd;


    //pour type
	snprintf(path_type,256,"tasks/%lu/cmd/type",task_id);
	read_uint16_be(path_type, &type);

	printf("type : %x\n", type);
	if(type == 0x5349){
		snprintf(path_argv, 1024,"tasks/%lu/cmd/argv",task_id);
		printf("avant print 32 %s\n", path_argv);

		read_uint32_be(path_argv,&argc);

		fd_argc = open(path_argv, O_RDONLY);
		printf("chemin argc : %s\n",path_argv);
		if(fd_argc<0){
			perror("open argc");
			exit(1);
		}

		lseek(fd_argc, sizeof(argc),SEEK_CUR); //pour ignorer argc
		cmd->argc = argc;

		printf("premier for %d\n",cmd->argc);
		cmd->argv = malloc(cmd->argc*sizeof(argv_type*));
		for(size_t i = 0; i<cmd->argc;i++){ //on parcourt les arguments(entier + string), l'entier c'est le nb de char du string
			read(fd_argc, &cmd->argv[i].str_size, sizeof(uint32_t));
			cmd->argv[i].str_size = be32toh(cmd->argv[i].str_size);
			printf("entre read et cmd %d\n",cmd->argv[i].str_size);
			printf("i : %d\n", i);
			cmd->argv[i].str = malloc(sizeof(uint8_t)*cmd->argv[i].str_size); //on alloue de la memeoire pour le string
			printf("deuxcieme for %d\n",i);
			for(size_t j = 0; j<cmd->argv[i].str_size; j++){ //parcours du string à la position i
				printf("j : %d %d\n",j,cmd->argv[i].str_size);
				read(fd_argc, &cmd->argv[i].str[j], sizeof(uint8_t)); //on lit chaque char à la posiiton j du string
			}
		}
	}
	cmd->type = type;
	return cmd;
}

//fonction pour lire le fichier timing
timing_type read_timing(uint64_t task_id){
	char path[100]; //pour sotcker le chemin du fichier
	int fd; //descripteur pour le fichier timing
	uint64_t min;
	uint32_t hrs;
	uint16_t days;
	
	sprintf(path,"tasks/%lu/timing",task_id);//chemin
	fd = open(path, O_RDONLY); 
	printf("chemion timing : %s\n", path);
	if(fd<0){
		perror("open");
		exit(1);
	}

	//lecture minutes sur 8 octets
	if(read(fd,&min,8) != 8){
		close(fd);
		perror("read minutes");
		exit(1);
	}
	//lecture heures sur 4 octets
	if(read(fd,&hrs,4) != 4){
		close(fd);
		perror("read hours");
		exit(1);
	}
	//lecture jours sur 1 octet
	if(read(fd,&days,1)!=1){
		perror("read days");
		exit(1);
	}

	close(fd);

	//conversion big-endian en little-endian
	int minutes = be64toh(min);
	int hours = be32toh(hrs);

	printf("minutes : %u\n heures : %u\n jour : %u\n", minutes,hours,days);

	timing_type res;
	res.minutes = min;
	res.hours = hrs;
	res.daysofweek = days;

	return res;
}

//fonction pour lire les fichiers times-exitcodes
int read_times_exitcodes(uint64_t task_id){
	char path[100];
	int fd; //descripteur pour le fichier times-exitcodes
	sprintf(path, "tasks/%lu/times-exitcodes",task_id);

	fd = open(path,O_RDONLY);
	if(fd<0){
		printf("tâche jamais exécutée\n");
		return -1;
	}

	//récupérer taille fichier
	struct stat st;
	fstat(fd,&st);
	off_t size=st.st_size;

	printf("taille du fichier %lu\n",size);

	//calculer le nombre d'exécutions (10 octets par exécutrion)
	int count = size/10;
	printf("nb d'exécutions détectées : %d\n",count);

	if(count==0){
		close(fd);
		return -1;
	}
    char *dates=malloc(count*64);
	int pos_dates=0;
	if(!dates){
		perror("malloc date");
		close(fd);
		return -1;
	}
	//lecture chaque exécution
	for(int i =0; i<count; i++){
		int64_t time_bigendian; //lire le champ TIME
		uint16_t exitcode_bigendian; //lire le champ EXITCODE

		//lecture des octets correspondant à chaque champ
		if(read(fd,&time_bigendian,8) != 8){
			close(fd);
			free(dates);
			return -1;
		}

		if(read(fd,&exitcode_bigendian, 2) !=2){
			close(fd);
			free(dates);
			return -1;
		}

		//conversions
		int64_t time = be64toh(time_bigendian);
		uint16_t exitcode = be16toh(exitcode_bigendian);

		//conversion en date lisible
        if(time>0){
            char* date =ctime((time_t*)&time);
            if(date){
				size_t len= strlen(date);
            	if(len > 0 && date[len-1] == '\n') date[len-1] = '\0';

                // Construire la ligne à envoyer
               pos_dates += snprintf(dates+pos_dates, count*64 - pos_dates, "date : %s | %s\n", date, exitcode==0xFFFF ? "erreur" : "sortie");
            }
        }

		if(exitcode == 0xFFFF){
			printf("erreur\n");
		}else{
			printf("sortie\n");
		}
	}
	if(pipes){
	    send_reply(pipes, 0x4f4b /*OK*/, dates, pos_dates);
    }
	free(dates);
	close(fd);

	return 0;
}

int read_text_file(const char *path, char *buf, size_t size){
	int fd = open(path, O_RDONLY);	
	if(fd < 0){
		return -1;
	}	

	ssize_t r = read(fd, buf, size -1);
	close(fd);
	if(r < 0){
		return -1;
	}
	buf[r] = '\0'; //fin de la chaîne

	if(r > 0 && buf[r - 1] == '\n'){
		buf[r - 1] = '\0'; //supprimer le saut de ligne final
	}
	return 0;
}

void list(void){
	printf("début liste\n");
	DIR *dirp;
	struct dirent *entry; //stocker entrées du répertoire
	char **tab_id = NULL; //tab pour les noms des réportoires
	size_t count = 0; //nb d'id dans le répertoire

	dirp = opendir("tasks");

	if(dirp == NULL){
		const char *err="impossiblme d'ouvrir tasks";
		perror("opendir");
		send_reply(pipes,0x4552 /*ER*/,(void*)err, strlen(err));
		return;
	}

	//parcours de tasks
	while ((entry=readdir(dirp))){
		printf("nom fichier : %s\n",entry->d_name);
    	if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0){
    		continue;
    	}

    	if(is_number(entry->d_name)){ //vérifie si le nom est un nombre
    		char **tmp = realloc(tab_id,sizeof(char*) * (count+1)); //ajout de l'id au tab
    		if(!tmp){
    			perror("realloc");
				//on libère l'espace
				for(size_t j=0;j<count;j++) free(tab_id[j]);
				free(tab_id);
    			closedir(dirp);
    			return;
    		}
			tab_id = tmp;
    		tab_id[count] = strdup(entry->d_name); //copie du nom de l'id dans le tab

    		count++;
    	}
    }

    closedir(dirp);

    if(count ==0){
    	const char *msg="Aucune tâche trouvée";
		send_reply(pipes, 0x4f4b /*OK*/, (void*)msg, strlen(msg));
    	return;
    }

	//trier les id
    qsort(tab_id,count,sizeof(char*), comparer_string);
    /*
	size_t bufsize = 4096 ; //4096 car taille max d'un message dans un tube 
	char *buffer = malloc(bufsize);
	if(buffer == NULL){
		perror("malloc buffer list");
		//libération de tab_id
		for(size_t j=0;j<count;j++){
			free(tab_id[j]);
		}
		free(tab_id);
		return;
	}
	*/
	size_t pos = 0;

	printf("count : %d\n", count);
	//pour chaque id on lit les fichiers minute, hour, day et on construit la chaîne à envoyer
    for(size_t i = 0;i<count; i++){
    	char path[256]; //pour stocker le chemin des fichiers
		snprintf(path,sizeof(path), "%s",tab_id[i]);

		printf("timing\n");
		timing_type res_timing = read_timing((uint64_t)strtoull(tab_id[i], NULL, 10));
		

		//Pour les taches de séquence (SQ)
		/*
		if(type == 0x5351){
			int idx =0; //index pour les commandes de la séquence
			int first_cmd = 1 ; 

			while(1){
				char seq_cmd_path[256]; //chemin vers la cmd de la séquence
				char seq_cmd[256]; //pour stocker la commande lue
				
				snprintf(seq_cmd_path, sizeof(seq_cmd_path), "%s/seq_cmd_%d", path, idx);
				
				if(read_text_file(seq_cmd_path, seq_cmd, sizeof(seq_cmd)) < 0) break; 

				//on ajoute successivement les commandes de la séquence
				if(!first_cmd){
					strcat(cmd, " ; ");
				}

				strcat(cmd,"( ");
				strcat(cmd, seq_cmd);
				strcat(cmd, " )");

				first_cmd = 0; 
				idx++; 
			}

			if(cmd[0] == '\0'){ //aucune commande lue
				strcpy(cmd, "??");
			}
		}else{
			strcpy(cmd, "??"); //type inconnu
		}
		
		
		//la ligne que l'on va envoyer
		int res = snprintf(NULL, 0, "%d: %d %d %s %s\n", tab_id[i],minute,hour,day,cmd);
		if(pos + res + 1 > bufsize){
			bufsize *=2;
			buffer = realloc(buffer, bufsize);
		}
		*/
		printf("command\n");
		struct command2* cmd = read_command((uint64_t)strtoull(tab_id[i], NULL, 10));
		printf("apres command\n");

		//on remplit le tube de réponse à la main
		write(pipes->reply_fd, (uint16_t)0x4f4b, sizeof(uint16_t)); //écriture OK
		write(pipes->reply_fd, (uint64_t)strtoull(tab_id[i], NULL, 10), sizeof(uint64_t)); //écriture task_id
		printf("après ecrite task id\n");
		write(pipes->reply_fd, res_timing.minutes, sizeof(uint64_t)); //écriture minutes
		write(pipes->reply_fd, res_timing.hours, sizeof(uint32_t)); //écrirue heures
		write(pipes->reply_fd, res_timing.daysofweek, sizeof(uint8_t)); //écritue jour de la semaine
		printf("après ecriture jour de la seiman\n");
		if(cmd->type == 0x5349){
			write(pipes->reply_fd, cmd->type, sizeof(uint16_t)); //écriture type
			write(pipes->reply_fd, cmd->argc, sizeof(uint32_t)); //écriture nombre d'arguments
			printf("avant for\n");
			for(size_t i = 0; i<cmd->argc; i++){
				printf("for\n");
				write(pipes->reply_fd, cmd->argv->str_size, sizeof(uint32_t)); //écriture le string
				write(pipes->reply_fd, cmd->argv->str, sizeof(uint8_t)*cmd->argv->str_size);
			}
		}
		printf("apres if\n");

		//pos += snprintf(buffer + pos, bufsize - pos, "%s: %s %s %s %s\n", tab_id[i],minute,hour,day,cmd);
		//free(tab_id[i]);
		printf("free tab_id[i]\n");
	}
	free(tab_id);
	printf("fin list\n");
	//buffer[pos] = '\0';
	//printf("buffer : %s taille buffer : %u\n",buffer,pos);
	//send_reply(pipes, 0x4f4b /*OK*/, buffer, (size_t)pos);
	//free(buffer);
}


void create(void){
	printf("CREATE\n");
}

void combine(void){
	printf("COMBINE\n");
}

void remove_task(uint64_t task_id){
	printf("REMOVE_TASK\n");
}

void times_exitcodes(uint64_t task_id){
	printf("TIMES_EXITCODES\n");
	read_times_exitcodes(task_id);
}

void print_stdout(uint64_t task_id){
	printf("STDOUT\n");
	char path[128]; 
	sprintf(path,"tasks/%lu/stdout", task_id); //on met dans path le chemin du fichier stdout de la tâche
	
	int fd = open(path, O_RDONLY); //descripteur pour le fichier stdout
	if(fd < 0){
		const char *err="Erreur lors de l'ouverture du fichier\n";
		send_reply(pipes, 0x4552 /*ER*/, (void*)err, strlen(err));
		return; 
	}

	//Lire la taille du fichier
	off_t size = lseek(fd,0,SEEK_END);
	lseek(fd,0,SEEK_SET);//on remet le curseur au début du fichier

	if(size == 0){
		const char *err="Erreur : le fichier est vide\n";
		close(fd);
		send_reply(pipes, 0x4552 /*ER*/, (void*)err, strlen(err));
		return; 
	}

	//Lire le contenu du fichier
	char *buffer = malloc(size + 1);
	if(buffer == NULL){
		printf("Erreur d'allocation mémoire\n");
		close(fd);
		return; 
	}

	read(fd, buffer, size); 
	buffer[size] = '\0'; //pour ajoueter un caractère de fin de chaîne 
	send_reply(pipes, 0x4F4B /*OK*/, buffer, size);
	free(buffer); 
	close(fd); 

}

void print_stderr(uint64_t task_id){
	printf("STDERR\n");
	char path[100]; 
	sprintf(path,"tasks/%lu/stderr", task_id); //on met dans path le chemin du fichier stdout de la tâche
	
	int fd = open(path, O_RDONLY); //descripteur pour le fichier stderr
	if(fd < 0){
		const char *err="Erreur lors de l'ouverture du fichier \n";
		send_reply(pipes, 0x4552 /*ER*/, (void*)err, strlen(err));
		return; 
	}

	//Lire la taille du fichier
	off_t size = lseek(fd,0,SEEK_END);
	lseek(fd,0,SEEK_SET);//on remet le curseur au début du fichier

	if(size == 0){
		const char *err="Erreur : le fichier est vide\n";
		send_reply(pipes, 0x4552 /*ER*/, (void*)err, strlen(err));
		close(fd);
		return; 
	}

	//Lire le contenu du fichier
	char *buffer = malloc(size + 1);
	if(buffer == NULL){
		const char *err="Erreur d'allocation mémoire\n";
		send_reply(pipes, 0x4552 /*ER*/, (void*)err, strlen(err));
		close(fd);
		return; 
	}

	size_t n=read(fd, buffer, size);
	if(n == 0){
		const char *err="Erreur de lecture du file\n";
		send_reply(pipes, 0x4552 /*ER*/, (void*)err, strlen(err));
		free(buffer);
		close(fd);
		return; 
	}
	buffer[size] = '\0'; //pour ajoueter un caractère de fin de chaîne 
	send_reply(pipes, 0x4F4B /*OK*/, buffer, size);//on affiche le contenu du fichier
	free(buffer); 
	close(fd);

}

void terminate(void){
	send_reply(pipes, 0x4F4B /*OK*/, NULL, 0);
	free_pipes(pipes);
	exit(0);
}

void execute(uint16_t opcode, uint64_t task_id){
	//on appelle la bonne fonction selon la requête de tadmor
	switch(opcode){
			case 0x4c53://('LS') : LIST -- lister toutes les tâches
				printf("avant list\n");
				list();
				printf("apres list\n");
				break;
			case 0x4352://('CR') : CREATE -- créer une nouvelle tâche simple
				create();
				break;
			case 0x4342://('CB') : COMBINE -- créer une nouvelle tâche par combinaison de tâches préexistantes
				combine();
				break;
			case 0x524d://('RM') : REMOVE -- supprimer une tâche
				remove_task(task_id);
				break;
			case 0x5458://('TX') : TIMES_EXITCODES -- lister l'heure d'exécution et la valeur de retour de toutes les exécutions précédentes d'une tâche
				times_exitcodes(task_id);
				break;
			case 0x534f://('SO') : STDOUT -- afficher la sortie standard de la dernière exécution complète d'une tâche
				print_stdout(task_id);
				break;
			case 0x5345://('SE') : STDERR -- afficher la sortie erreur standard de la dernière exécution complète d'une tâche
				print_stderr(task_id);
				break;
			case 0x4b49://('TM') : TERMINATE -- terminer le démon
				terminate();
				break;
			default:
				//printf("Requête invalide\n");
				if (pipes) {
					const char *err = "Requête invalide\n";
				    printf("opcode: 0x%04X\n", opcode);

					send_reply(pipes, 0x4552, err, strlen(err));
				}
				break;
		}
}

int main(){
	char *pipes_dir = default_dir();
	 //printf("chemin pipes: %s\n", pipes_dir);
	//initialiser la communication

	pipes = init_pipes(pipes_dir);

	if(!pipes){
		fprintf(stderr, "Erreur init pipes\n");
		exit(EXIT_FAILURE);
	}

	//struct pour notifier quand quelqu'un écrit dans le tube
	struct pollfd poll_fds[1];
    poll_fds[0].fd = pipes->request_fd;
    poll_fds[0].events = POLLIN; //POLLIN = si y a des données à lire

	//chargement toutes les taches de l'arborescence
	load_all_tasks(); //ça récupère tasks[] et nb_tasks
	printf("tâches chargées : %zu\n", tasks_count);

	printf("DÉMON LANCÉ\n");
	//le démon ne s'arrête jamais sauf si on lui demande	
		//cooldown();
		//request_t request;
		//int r = read_request(pipes, &request); //lecture requête depuis le tube de requêtes
	sleep(2);
		int pid_request = fork();

		if(pid_request>0){
			while(1){
				request_t request;
				int poll_res = poll(poll_fds,1, 5000);//on attend que des données soient écrites

				if(poll_fds[0].revents == (POLLIN)){ //revents renvoie le type d'evenemetn qu'il y a eu dans le descripteur
					printf("if POLLIN\n");
		        	int r = read_request(pipes, &request); //lecture requête depuis le tube de requêtes

		        	if(r == 1){
					execute(request.opcode, request.task_id); //exécution de la requête
					}
		    	}
			}	
		}else{
			while(1){
				cooldown();
				//pour chaque task chargée
				for(size_t i=0; i<tasks_count; i++){
					time_t now = time(NULL);
					struct tm *current = localtime(&now);
					if(to_run_or_not_to_run(&tasks[i], current)){ //vérifie si la task doit s'exécuter
						//si oui on l'exécute
						pid_t pid = fork();
						if(pid==0){//l'enfant exécute la tache tandis que le parent continue la boucle
							uint16_t res = run_task(&tasks[i]);
							_exit(res);
						}
						
					}
				}
			}
		}
	return 0;
}
