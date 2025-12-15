#ifndef TYPES_H
#define TYPES_H

#include <stdint.h>
#include <stdbool.h>

#define TYPE_SI 0x5349 ///< Type de commande : Commande Simple. (0x5349)
#define TYPE_SQ 0x5351 ///< Type de commande : Séquence de commandes. (0x5351)

/**
 * @brief Définit la périodicité d'exécution d'une tâche.
 */
typedef struct {
    uint64_t minutes; ///< Masque binaire des minutes (0-59) pour l'exécution.
    uint32_t hours;   ///< Masque binaire des heures (0-23) pour l'exécution.
    uint8_t daysofweek; ///< Masque binaire des jours de la semaine (bit 0=Dimanche).
} timing_type;

//liste des arguments
typedef struct{
    uint32_t str_size; //nb de char d'un string
    char *str; //le string
} argv_type;


/**
 * @brief Représente une commande simple (#TYPE_SI) ou une séquence de commandes (#TYPE_SQ).
 */
typedef struct command {
    uint16_t type;///< Type de commande : TYPE_SI ou TYPE_SQ.
    char **argv;///< Liste des arguments pour TYPE_SI, ou NULL pour TYPE_SQ.
    uint32_t argc;///< Nombre d'arguments (TYPE_SI) ou de sous-commandes (TYPE_SQ).
    struct command *sous_commandes; ///< Tableau des sous-commandes pour TYPE_SQ, ou NULL pour TYPE_SI.
} command_type;

/**
 * @brief Structure complète représentant une tâche planifiée.
 */
typedef struct {
    uint64_t id;///< Identifiant unique de la tâche.
    timing_type timing;///< Périodicité d'exécution de la tâche.
    command_type cmd;///< Commande à exécuter.
    char *times_exitcodes_path; ///< Chemin vers le fichier d'enregistrement des exécutions passées.
} task_type;

typedef struct command2{
    uint16_t type;///< Type de commande : TYPE_SI ou TYPE_SQ.
    argv_type *argv;///< Liste des arguments pour TYPE_SI, ou NULL pour TYPE_SQ.
    uint32_t argc;///< Nombre d'arguments (TYPE_SI) ou de sous-commandes (TYPE_SQ).
    struct command2 *sous_commandes; ///< Tableau des sous-commandes pour TYPE_SQ, ou NULL pour TYPE_SI.
};


#endif