#ifndef CUSTOM_CONNECTOR_TAKEOVER_H
#define CUSTOM_CONNECTOR_TAKEOVER_H

/**
 * @file
 * Takes over once what `custom-provider`, this plugin's earlier name, kept for its user: the providers, their accounts and
 * keys, whether it is switched on, and the models chosen from it. Run by hand with every window closed, and gone from
 * this repository once the one install that has the earlier name is updated.
 *
 * It copies and never deletes: what stands under the earlier name stays, and what already stands under the new one is
 * kept as it is.
 */

#include <stdio.h>

#include "runtime/secrets.h"

/**
 * Takes over from the portable folder, the credential store and the secrets file `secrets` names, and the `home_count`
 * homes of loaders in `homes`, telling each step on `told` by name, never a key. 1 when all of it was taken over or
 * nothing was there; 0 when a step failed, said in `told`, after which it may be run again.
 */
int takeover_run(const char *portable, const runtime_secret_places *secrets, const char *const *homes, size_t home_count,
                 FILE *told);

#endif
