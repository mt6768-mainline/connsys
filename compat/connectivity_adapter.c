// SPDX-License-Identifier: GPL-2.0
#include <linux/gpio/consumer.h>
#include <linux/mmc/card.h>
#include <linux/mmc/core.h>
#include <linux/mmc/host.h>
#include <linux/mmc/sdio.h>
#include <linux/mmc/sdio_func.h>
#include <linux/sched/signal.h>
#include <linux/sched/debug.h>
#include <linux/stacktrace.h>
#include "connectivity_build_in_adapter.h"

void connectivity_export_show_stack(struct task_struct *task, unsigned long *sp)
{
	sched_show_task(task);
}

void connectivity_export_dump_thread_state(const char *name)
{
	struct task_struct *group, *task;

	rcu_read_lock();
	for_each_process_thread(group, task) {
		if (!strncmp(task->comm, name, TASK_COMM_LEN))
			sched_show_task(task);
	}
	rcu_read_unlock();
}

int connectivity_export_gpio_get_tristate_input(unsigned int pin)
{
	struct gpio_desc *desc;
	int ret;

	desc = gpio_to_desc(pin);
	if (!desc)
		return -ENODEV;
	ret = gpiod_direction_input(desc);
	if (ret)
		return ret;
	return gpiod_get_raw_value_cansleep(desc);
}

int connectivity_export_mmc_io_rw_direct(struct mmc_card *card, int write,
				       unsigned int fn, unsigned int addr,
				       u8 in, u8 *out)
{
	struct mmc_command cmd = {};
	int ret;

	/* The public function-zero helper rejects the CCCR abort register. */
	if (fn > 7 || addr > 0x1ffff)
		return -EINVAL;
	cmd.opcode = SD_IO_RW_DIRECT;
	cmd.arg = (write ? BIT(31) : 0) | fn << 28 | addr << 9 | in;
	if (write && out)
		cmd.arg |= BIT(27);
	cmd.flags = MMC_RSP_R5 | MMC_CMD_AC;
	ret = mmc_wait_for_cmd(card->host, &cmd, 0);
	if (ret)
		return ret;
	if (cmd.resp[0] & R5_ERROR)
		return -EIO;
	if (cmd.resp[0] & R5_FUNCTION_NUMBER)
		return -EINVAL;
	if (cmd.resp[0] & R5_OUT_OF_RANGE)
		return -ERANGE;
	if (out)
		*out = cmd.resp[0] & 0xff;
	return 0;
}
