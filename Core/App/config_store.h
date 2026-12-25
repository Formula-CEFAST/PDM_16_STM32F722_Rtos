#ifndef APP_CONFIG_STORE_H_
#define APP_CONFIG_STORE_H_

#include "pdm_config.h"

/* Le a ultima configuracao gravada inteira e valida. Se nao houver, nao mexe em *config. */
bool ConfigStore_Load(PdmConfig *config);

/* Grava e confere. O processador para por ate meio segundo: so com as saidas desligadas. */
bool ConfigStore_Save(const PdmConfig *config);

#endif /* APP_CONFIG_STORE_H_ */
