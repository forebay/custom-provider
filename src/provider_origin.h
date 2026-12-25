#ifndef CUSTOM_CONNECTOR_PROVIDER_ORIGIN_H
#define CUSTOM_CONNECTOR_PROVIDER_ORIGIN_H

/**
 * The origin of a provider's base url, `https://host[:port]` in lower case without the scheme's own port, into
 * `*origin`, freed by the caller; NULL for a url without a scheme or a host, which is never asked.
 *
 * @return 0 out of memory.
 */
int provider_origin(const char *base_url, char **origin);

#endif
