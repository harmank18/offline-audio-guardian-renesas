#include "hal_data.h"
#include "app_main.h"

void hal_entry(void)
{
    app_main();     /* never returns */
}
