/***************************************************************************
 * Copyright (c) 2005-2009, Broadcom Corporation.
 *
 *  Name: crystalhd_fleafuncs.c
 *
 *  Description:
 *		BCM70015 Linux driver HW layer.
 *
 *  HISTORY:
 *
 **********************************************************************
 * This file is part of the crystalhd device driver.
 *
 * This driver is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, version 2 of the License.
 *
 * This driver is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this driver.  If not, see <http://www.gnu.org/licenses/>.
 **********************************************************************/

/* flea_start.c: the BCM70015 start, stop and firmware functions of
 * crystalhd_fleafuncs.c, unchanged but for this: the chip's interrupts stay
 * masked (Windows 98 polls), and there is no power state machine. */
#include "crystalhd_hw.h"
#include "crystalhd_flea_ddr.h"

static void crystalhd_flea_core_reset(struct crystalhd_hw *hw)
{
	unsigned int pollCnt=0,regVal=0;

	dev_dbg(&hw->adp->pdev->dev,"[crystalhd_flea_core_reset]: Starting core reset\n");

	hw->pfnWriteDevRegister(hw->adp, BCHP_MISC3_RESET_CTRL,	0x01);

	pollCnt=0;
	while (1)
	{
		pollCnt++;
		regVal=0;

		msleep_interruptible(1);

		regVal = hw->pfnReadDevRegister(hw->adp, BCHP_MISC3_RESET_CTRL);

		if(!(regVal & 0x01))
		{
			/*
			-- Bit is 0, Reset is completed. Which means that
			-- wait for sometime and then allow other accesses.
			*/
			msleep_interruptible(1);
			break;
		}

		if(pollCnt > MAX_VALID_POLL_CNT)
		{
			printk("!!FATAL ERROR!! Core Reset Failure\n");
			break;
		}
	}

	msleep_interruptible(5);

	return;
}

static void crystalhd_flea_disable_interrupts(struct crystalhd_hw *hw)
{
	union FLEA_INTR_BITS_COMMON IntrMaskReg;
	/*
	-- Mask everything except the reserved bits.
	*/
	IntrMaskReg.WholeReg =0xffffffff;
	IntrMaskReg.Reserved1=0;
	IntrMaskReg.Reserved2=0;
	IntrMaskReg.Reserved3=0;
	IntrMaskReg.Reserved4=0;

	hw->pfnWriteDevRegister(hw->adp, BCHP_INTR_INTR_MSK_SET_REG, IntrMaskReg.WholeReg);

	return;
}

static void crystalhd_flea_clear_interrupts(struct crystalhd_hw *hw)
{
	union FLEA_INTR_BITS_COMMON	IntrStsValue;

	IntrStsValue.WholeReg = hw->pfnReadDevRegister(hw->adp, BCHP_INTR_INTR_STATUS);

	if(IntrStsValue.WholeReg)
	{
		hw->pfnWriteDevRegister(hw->adp, BCHP_INTR_INTR_CLR_REG, IntrStsValue.WholeReg);
		hw->pfnWriteDevRegister(hw->adp, BCHP_INTR_EOI_CTRL, 1);
	}

	return;
}

static bool crystalhd_flea_detect_ddr3(struct crystalhd_hw *hw)
{
	uint32_t regVal = 0;

	/*Set the Multiplexer to select the GPIO-6*/
	regVal = hw->pfnReadDevRegister(hw->adp, BCHP_SUN_TOP_CTRL_PIN_MUX_CTRL_0);

	/*Make sure that the bits-24:27 are reset*/
	if(regVal & 0x0f000000)
	{
		regVal = regVal & 0xf0ffffff; /*Clear bit 24-27 for selecting GPIO_06*/
		hw->pfnWriteDevRegister(hw->adp, BCHP_SUN_TOP_CTRL_PIN_MUX_CTRL_0, regVal);
	}

	regVal=0;
	/*Set the Direction of GPIO-6*/
	regVal = hw->pfnReadDevRegister(hw->adp, BCHP_GIO_IODIR_LO);

	if(!(regVal & BC_BIT(6)))
	{
		/*Set the Bit number 6 to make the GPIO6 as input*/
		regVal |= BC_BIT(6);
		hw->pfnWriteDevRegister(hw->adp, BCHP_GIO_IODIR_LO, regVal);
	}

	regVal=0;
	regVal = hw->pfnReadDevRegister(hw->adp,	BCHP_GIO_DATA_LO);

	/*If this bit is clear then have DDR-3 else we have DDR-2*/
	if(!(regVal & BC_BIT(6)))
	{
		dev_dbg(&hw->adp->pdev->dev,"DDR-3 Detected\n");
		return true;
	}
	dev_dbg(&hw->adp->pdev->dev,"DDR-2 Detected\n");
	return false;
}

static void crystalhd_flea_init_dram(struct crystalhd_hw *hw)
{
	int32_t ddr2_speed_grade[2];
	uint32_t sd_0_col_size, sd_0_bank_size, sd_0_row_size;
	uint32_t sd_1_col_size, sd_1_bank_size, sd_1_row_size;
	uint32_t ddr3_mode[2];
	uint32_t regVal;
	bool bDDR3Detected=false; /*Should be filled in using the detection logic. Default to DDR2 */

	/* On all designs we are using DDR2 or DDR3 x16 and running at a max of 400Mhz */
	/* Only one bank of DDR supported. The other is a dummy */

	ddr2_speed_grade[0] = DDR2_400MHZ;
	ddr2_speed_grade[1] = DDR2_400MHZ;
	sd_0_col_size = COL_BITS_10;
	sd_0_bank_size = BANK_SIZE_8;
	sd_0_row_size = ROW_SIZE_8K; /* DDR2 */
	/*	sd_0_row_size = ROW_SIZE_16K; // DDR3 */
	sd_1_col_size = COL_BITS_10;
	sd_1_bank_size = BANK_SIZE_8;
	sd_1_row_size = ROW_SIZE_8K;
	ddr3_mode[0] = 0;
	ddr3_mode[1] = 0;

	bDDR3Detected = crystalhd_flea_detect_ddr3(hw);
	if(bDDR3Detected)
	{
		ddr3_mode[0] = 1;
		sd_0_row_size = ROW_SIZE_16K; /* DDR3 */
		sd_1_row_size = ROW_SIZE_16K; /* DDR3 */

	}

	/* Step 1. PLL Init */
	crystalhd_flea_ddr_pll_config(hw, ddr2_speed_grade, 1, 0); /* only need to configure PLLs in TM0 */

	/* Step 2. DDR CTRL Init */
	crystalhd_flea_ddr_ctrl_init(hw, 0, ddr3_mode[0], ddr2_speed_grade[0], sd_0_col_size, sd_0_bank_size, sd_0_row_size, 0);

	/* Step 3 RTS Init - Real time scheduling memory arbiter */
	crystalhd_flea_ddr_arb_rts_init(hw);

	/* NAREN turn off ODT. The REF1 and SV1 and most customer designs allow this. */
	/* IF SOMEONE COMPLAINS ABOUT MEMORY OR DATA CORRUPTION LOOK HERE FIRST */

	/*hw->pfnWriteDevRegister(hw->adp, BCHP_DDR23_CTL_REGS_0_LOAD_EMODE_CMD, 0x02, false); */

	/*regVal = hw->pfnReadDevRegister(hw->adp, BCHP_DDR23_CTL_REGS_0_PARAMS3);
	regVal &= ~(BCHP_DDR23_CTL_REGS_0_PARAMS3_wr_odt_en_MASK);
	hw->pfnWriteDevRegister(hw->adp, BCHP_DDR23_CTL_REGS_0_PARAMS3, regVal);*/

	/*regVal = hw->pfnReadDevRegister(hw->adp, BCHP_DDR23_PHY_BYTE_LANE_1_DRIVE_PAD_CTL);
	regVal |= BCHP_DDR23_PHY_BYTE_LANE_1_DRIVE_PAD_CTL_seltxdrv_ci_MASK;
	hw->pfnWriteDevRegister(hw->adp, BCHP_DDR23_PHY_BYTE_LANE_1_DRIVE_PAD_CTL, regVal);

	regVal = hw->pfnReadDevRegister(hw->adp, BCHP_DDR23_PHY_BYTE_LANE_0_DRIVE_PAD_CTL);
	regVal |= BCHP_DDR23_PHY_BYTE_LANE_0_DRIVE_PAD_CTL_seltxdrv_ci_MASK;
	hw->pfnWriteDevRegister(hw->adp, BCHP_DDR23_PHY_BYTE_LANE_0_DRIVE_PAD_CTL, regVal);*/

	regVal = hw->pfnReadDevRegister(hw->adp, BCHP_DDR23_PHY_BYTE_LANE_1_CLOCK_PAD_DISABLE);
	regVal |= BCHP_DDR23_PHY_BYTE_LANE_1_CLOCK_PAD_DISABLE_clk_pad_dis_MASK;
	hw->pfnWriteDevRegister(hw->adp, BCHP_DDR23_PHY_BYTE_LANE_1_CLOCK_PAD_DISABLE, regVal);

	regVal = hw->pfnReadDevRegister(hw->adp, BCHP_DDR23_PHY_BYTE_LANE_0_READ_CONTROL);
	regVal &= ~(BCHP_DDR23_PHY_BYTE_LANE_0_READ_CONTROL_dq_odt_enable_MASK);
	hw->pfnWriteDevRegister(hw->adp, BCHP_DDR23_PHY_BYTE_LANE_0_READ_CONTROL, regVal);

	regVal = hw->pfnReadDevRegister(hw->adp, BCHP_DDR23_PHY_BYTE_LANE_1_READ_CONTROL);
	regVal &= ~(BCHP_DDR23_PHY_BYTE_LANE_1_READ_CONTROL_dq_odt_enable_MASK);
	hw->pfnWriteDevRegister(hw->adp, BCHP_DDR23_PHY_BYTE_LANE_1_READ_CONTROL, regVal);

	return;
}

static bool crystalhd_flea_detect_fw_alive(struct crystalhd_hw *hw)
{
	uint32_t pollCnt		= 0;
	uint32_t hbCnt			= 0;
	uint32_t heartBeatReg1	= 0;
	uint32_t heartBeatReg2	= 0;
	bool	 bRetVal		= false;

	heartBeatReg1 = hw->pfnReadDevRegister(hw->adp, HEART_BEAT_REGISTER);
	while(1)
	{
		heartBeatReg2 = hw->pfnReadDevRegister(hw->adp, HEART_BEAT_REGISTER);
		if(heartBeatReg1 != heartBeatReg2) {
			hbCnt++;
			heartBeatReg1 = heartBeatReg2;
		}

		if(hbCnt >= HEART_BEAT_POLL_CNT) {
			bRetVal = true;
			break;
		}

		pollCnt++;
		if(pollCnt >= FLEA_MAX_POLL_CNT) {
			bRetVal = false;
			break;
		}

		msleep_interruptible(1);
	}

	return bRetVal;
}

static void crystalhd_flea_init_temperature_measure (struct crystalhd_hw *hw, bool bTurnOn)
{
	hw->TemperatureRegVal=0;

	if(bTurnOn) {
		hw->pfnWriteDevRegister(hw->adp, BCHP_CLK_TEMP_MON_CTRL, 0x3);
		hw->pfnWriteDevRegister(hw->adp, BCHP_CLK_TEMP_MON_CTRL, 0x203);
	} else {
		hw->pfnWriteDevRegister(hw->adp, BCHP_CLK_TEMP_MON_CTRL, 0x103);
	}

	return;
}

BC_STATUS crystalhd_flea_download_fw(struct crystalhd_hw *hw, uint8_t *pBuffer, uint32_t buffSz)
{
	uint32_t pollCnt=0,regVal=0;
	uint32_t borchStachAddr=0;
	uint32_t *pCmacSig=NULL,cmacOffset=0,i=0;
	/*uint32_t BuffSz = (BuffSzInDWords * 4); */
	/*uint32_t HBCnt=0; */

	bool bRetVal = true;
	bool bSecure = true; // Default production cards. Can be false only for internal Broadcom dev cards

	dev_dbg(&hw->adp->pdev->dev, "[%s]: Sz:%d\n", __func__, buffSz);

/*
 *-- Step 1. Enable the SRCUBBING and DRAM SCRAMBLING
 *-- Step 2. Poll for SCRAM_KEY_DONE_INT.
 *-- Step 3. Write the BORCH and STARCH addresses.
 *-- Step 4. Write the firmware to DRAM.
 *-- Step 5. Write the CMAC to SCRUB->CMAC registers.
 *-- Step 6. Write the ARM run bit to 1.
 *-- Step 7. Poll for BOOT verification done interrupt.
 */

	/* First validate that we got data in the FW buffer */
	if (buffSz == 0)
		return BC_STS_ERROR;

/*-- Step 1. Enable the SRCUBBING and DRAM SCRAMBLING. */
/*   Can we set both the bits at the same time?? Security Arch Doc describes the steps */
/*   and the first step is to enable scrubbing and then scrambling. */

	if(bSecure)
	{
		dev_dbg(&hw->adp->pdev->dev,"[crystalhd_flea_download_fw]: step 1. Enable scrubbing\n");

		/* Enable Scrubbing */
		regVal = hw->pfnReadDevRegister(hw->adp, BCHP_SCRUB_CTRL_SCRUB_ENABLE);
		regVal |= SCRUB_ENABLE_BIT;
		hw->pfnWriteDevRegister(hw->adp, BCHP_SCRUB_CTRL_SCRUB_ENABLE, regVal);

		/* Enable Scrambling */
		regVal |= DRAM_SCRAM_ENABLE_BIT;
		hw->pfnWriteDevRegister(hw->adp, BCHP_SCRUB_CTRL_SCRUB_ENABLE, regVal);


		//-- Step 2. Poll for SCRAM_KEY_DONE_INT.
		dev_dbg(&hw->adp->pdev->dev,"[crystalhd_flea_download_fw]: step 2. Poll for SCRAM_KEY_DONE_INT\n");

		pollCnt=0;
		while(pollCnt < FLEA_MAX_POLL_CNT)
		{
			regVal = hw->pfnReadDevRegister(hw->adp, BCHP_WRAP_MISC_INTR2_PCI_STATUS);

			if(regVal & SCRAM_KEY_DONE_INT_BIT)
				break;

			pollCnt++;
			msleep_interruptible(1); /*1 Milli Sec delay*/
		}

		/* -- Will Assert when we do not see SCRAM_KEY_DONE_INTERRUPT */
		if(!(regVal & SCRAM_KEY_DONE_INT_BIT))
		{
			dev_err(&hw->adp->pdev->dev,"[crystalhd_flea_download_fw]: step 2. Did not get scram key done interrupt.\n");
			return BC_STS_ERROR;
		}
	}

	/*Clear the interrupts by writing the register value back*/
	regVal &= 0x00FFFFFF; /*Mask off the reserved bits.[24-31] */
	hw->pfnWriteDevRegister(hw->adp, BCHP_WRAP_MISC_INTR2_PCI_CLEAR, regVal);

/*-- Step 3. Write the BORCH and STARCH addresses. */
	borchStachAddr = GetScrubEndAddr(buffSz);
	if(!bSecure)
		borchStachAddr = (buffSz - 1) & BCHP_SCRUB_CTRL_BORCH_END_ADDRESS_BORCH_END_ADDR_MASK;

	hw->pfnWriteDevRegister(hw->adp, BCHP_SCRUB_CTRL_BORCH_END_ADDRESS, borchStachAddr);
	hw->pfnWriteDevRegister(hw->adp, BCHP_SCRUB_CTRL_STARCH_END_ADDRESS, borchStachAddr);

	/*
	 *	Now the command address is
	 *	relative to firmware file size.
	 */
	/*FWIFSetFleaCmdAddr(pHWExt->pFwExt, */
	/*		borchStachAddr+1+DDRADDR_4_FWCMDS); */

	hw->fwcmdPostAddr = borchStachAddr+1+DDRADDR_4_FWCMDS;
	hw->fwcmdPostMbox = FW_CMD_POST_MBOX;
	hw->fwcmdRespMbox = FW_CMD_RES_MBOX;
	/*FleaSetRxPicFireAddr(pHWExt,borchStachAddr); */
	hw->FleaRxPicDelAddr = borchStachAddr + 1 + HOST_TO_FW_PIC_DEL_INFO_ADDR;
	hw->FleaFLLUpdateAddr = borchStachAddr + 1 + HOST_TO_FW_FLL_ADDR;

	dev_dbg(&hw->adp->pdev->dev,"[crystalhd_flea_download_fw]: step 3. Write the BORCH and STARCH addresses. %x:%x, %x:%x\n",
			BCHP_SCRUB_CTRL_BORCH_END_ADDRESS,
			borchStachAddr,
			BCHP_SCRUB_CTRL_STARCH_END_ADDRESS,
			borchStachAddr );

/*-- Step 4. Write the firmware to DRAM. [Without the Signature, 32-bit access to DRAM] */

	dev_dbg(&hw->adp->pdev->dev,"[crystalhd_flea_download_fw]: step 4. Write the firmware to DRAM. Sz:%d Bytes\n",
			buffSz - FLEA_FW_SIG_LEN_IN_BYTES - LENGTH_FIELD_SIZE);

	if(bSecure)
		hw->pfnDevDRAMWrite(hw, FW_DOWNLOAD_START_ADDR, (buffSz - FLEA_FW_SIG_LEN_IN_BYTES - LENGTH_FIELD_SIZE)/4, (uint32_t *)pBuffer);
	else
		hw->pfnDevDRAMWrite(hw, FW_DOWNLOAD_START_ADDR, buffSz/4, (uint32_t*)pBuffer);

/* -- Step 5. Write the signature to CMAC register. */
/*
-- This is what we need to write to CMAC registers.
==================================================================================
Register							Offset				Boot Image CMAC
														Value
==================================================================================
BCHP_SCRUB_CTRL_BI_CMAC_31_0		0x000f600c			CMAC Bits[31:0]
BCHP_SCRUB_CTRL_BI_CMAC_63_32		0x000f6010			CMAC Bits[63:32]
BCHP_SCRUB_CTRL_BI_CMAC_95_64		0x000f6014			CMAC Bits[95:64]
BCHP_SCRUB_CTRL_BI_CMAC_127_96		0x000f6018			CMAC Bits[127:96]
==================================================================================
*/

	if(bSecure)
	{
		dev_dbg(&hw->adp->pdev->dev,"[crystalhd_flea_download_fw]: step 5. Write the signature to CMAC register.\n");
		cmacOffset = buffSz - FLEA_FW_SIG_LEN_IN_BYTES;
		pCmacSig = (uint32_t *) &pBuffer[cmacOffset];

		for(i=0;i < FLEA_FW_SIG_LEN_IN_DWORD;i++)
		{
			uint32_t offSet = (BCHP_SCRUB_CTRL_BI_CMAC_127_96 - (i * 4));

			hw->pfnWriteDevRegister(hw->adp, offSet, cpu_to_be32(*pCmacSig));

			pCmacSig++;
		}
	}

/*-- Step 6. Write the ARM run bit to 1. */
/*   We need a write back because we do not want to change other bits */
	dev_dbg(&hw->adp->pdev->dev,"[crystalhd_flea_download_fw]: step 6. Write the ARM run bit to 1.\n");

	regVal = hw->pfnReadDevRegister(hw->adp, BCHP_ARMCR4_BRIDGE_REG_BRIDGE_CTL);
	regVal |= ARM_RUN_REQ_BIT;
	hw->pfnWriteDevRegister(hw->adp, BCHP_ARMCR4_BRIDGE_REG_BRIDGE_CTL, regVal);

	if(bSecure)
	{
		/* -- Step 7. Poll for Boot Verification done/failure interrupt.*/
		dev_dbg(&hw->adp->pdev->dev,"[crystalhd_flea_download_fw]: step 7. Poll for Boot Verification done/failure interrupt.\n");
		pollCnt=0;
		while(1)
		{
			regVal = hw->pfnReadDevRegister(hw->adp, BCHP_WRAP_MISC_INTR2_PCI_STATUS);

			if(regVal & BOOT_VER_FAIL_BIT )
			{
				dev_err(&hw->adp->pdev->dev,"[crystalhd_flea_download_fw]: step 7. Error bit occured. RetVal:%x\n", regVal);

				bRetVal = false;
				break;
			}

			if(regVal & BOOT_VER_DONE_BIT)
			{
				dev_dbg(&hw->adp->pdev->dev,"[crystalhd_flea_download_fw]: step 7. Done  RetVal:%x\n", regVal);

				bRetVal = true; /*This is the only place we return TRUE from*/
				break;
			}

			pollCnt++;
			if( pollCnt >= FLEA_MAX_POLL_CNT )
			{
				dev_err(&hw->adp->pdev->dev,"[crystalhd_flea_download_fw]: step 7. Both done and failure bits are not set.\n");
				bRetVal = false;
				break;
			}

			msleep_interruptible(5); /*5 Milli Sec delay*/
		}

		if( !bRetVal )
		{
			dev_info(&hw->adp->pdev->dev,"[crystalhd_flea_download_fw]: step 7. Firmware image signature failure.\n");
			return BC_STS_ERROR;
		}

		/*Clear the interrupts by writing the register value back*/
		regVal &= 0x00FFFFFF; //Mask off the reserved bits.[24-31]
		hw->pfnWriteDevRegister(hw->adp, BCHP_WRAP_MISC_INTR2_PCI_CLEAR, regVal);

		msleep_interruptible(10); /*10 Milli Sec delay*/
	}
	else
		bRetVal = true;

	/*
	   -- It was seen on Dell390 systems that the firmware command was fired before the
	   -- firmware was actually ready to accept the firmware commands. The driver did
	   -- not recieve a response for the firmware commands and this was causing the DIL to timeout
	   -- ,reclaim the resources and crash. The following code looks for the heartbeat and
	   -- to make sure that we return from this function only when we get the heart beat making sure
	   -- that the firmware is running.
	   */

	bRetVal = crystalhd_flea_detect_fw_alive(hw);
	if( !bRetVal )
	{
		dev_info(&hw->adp->pdev->dev,"[crystalhd_flea_download_fw]: step 8. Detect firmware heart beat failed.\n");
		return BC_STS_ERROR;
	}

	dev_dbg(&hw->adp->pdev->dev, "[%s]: Complete.\n", __func__);
	return BC_STS_SUCCESS;
}

bool crystalhd_flea_start_device(struct crystalhd_hw *hw)
{
	uint32_t	regVal	= 0;
	bool		bRetVal = false;

	/*
	-- Issue Core reset to bring in the default values in place
	*/
	crystalhd_flea_core_reset(hw);

	/*
	-- If the gisb arbitar register is not set to some other value
	-- and the firmware crashes, we see a NMI since the hardware did
	-- not respond to a register read at all. The PCI-E trace confirms the problem.
	-- Right now we are setting the register values to 0x7e00 and will check later
	-- what should be the correct value to program.
	*/
	hw->pfnWriteDevRegister(hw->adp, BCHP_SUN_GISB_ARB_TIMER, 0xd80);

	/*
	-- Disable all interrupts
	*/
	crystalhd_flea_clear_interrupts(hw);
	crystalhd_flea_disable_interrupts(hw);

	/*
	-- Enable the option for getting the done count in
	-- Rx DMA engine.
	*/
	regVal = hw->pfnReadDevRegister(hw->adp, BCHP_MISC1_DMA_DEBUG_OPTIONS_REG);
	regVal |= 0x10;
	hw->pfnWriteDevRegister(hw->adp, BCHP_MISC1_DMA_DEBUG_OPTIONS_REG, regVal);

	/*
	-- Enable the TX DMA Engine once on startup.
	-- This is a new bit added.
	*/
	hw->pfnWriteDevRegister(hw->adp, BCHP_MISC1_TX_DMA_CTRL, 0x01);

	/*
	-- Enable the RX3 DMA Engine once on startup.
	-- This is a new bit added.
	*/
	hw->pfnWriteDevRegister(hw->adp, BCHP_MISC1_HIF_DMA_CTRL, 0x01);

	/*
	-- Set the Run bit for RX-Y and RX-UV DMA engines.
	*/
	hw->pfnWriteDevRegister(hw->adp, BCHP_MISC1_Y_RX_SW_DESC_LIST_CTRL_STS, 0x01);

	/*
	-- Make sure Early L1 is disabled - NAREN - This will not prevent the device from entering L1 under active mode
	*/
	regVal = hw->pfnReadDevRegister(hw->adp, BCHP_MISC_PERST_CLOCK_CTRL);
	regVal &= ~BCHP_MISC_PERST_CLOCK_CTRL_EARLY_L1_EXIT_MASK;
	hw->pfnWriteDevRegister(hw->adp, BCHP_MISC_PERST_CLOCK_CTRL, regVal);

	crystalhd_flea_init_dram(hw);

	msleep_interruptible(5);

	/* Enable the Single Shot Transaction on PCI by disabling the */
	/* bit 29 of transaction configuration register */

	regVal = hw->pfnReadDevRegister(hw->adp, BCHP_PCIE_TL_TRANSACTION_CONFIGURATION);
	regVal &= (~(BC_BIT(29)));
	hw->pfnWriteDevRegister(hw->adp, BCHP_PCIE_TL_TRANSACTION_CONFIGURATION, regVal);

	crystalhd_flea_init_temperature_measure(hw,true);


	/*
	-- Interrupts stay masked: clear what is pending
	*/
	crystalhd_flea_clear_interrupts(hw);

	/*
	-- This is the only time we set this pointer for Flea.
	-- Since there is no stop the pointer is not reset anytime....
	-- except for fatal errors.
	*/

	msleep_interruptible(1);

	return bRetVal;
}

bool crystalhd_flea_stop_device(struct crystalhd_hw *hw)
{
	uint32_t regVal=0, pollCnt=0;

	/*
	-- Issue the core reset so that we
	-- make sure there is nothing running.
	*/
	crystalhd_flea_core_reset(hw);

	crystalhd_flea_init_temperature_measure(hw, false);

	/*
	-- If the gisb arbitrater register is not set to some other value
	-- and the firmware crashes, we see a NMI since the hardware did
	-- not respond to a register read at all. The PCI-E trace confirms the problem.
	-- Right now we are setting the register values to 0x7e00 and will check later
	-- what should be the correct value to program.
	*/
	hw->pfnWriteDevRegister(hw->adp, BCHP_SUN_GISB_ARB_TIMER, 0xd80);

	/*
	-- Disable the TX DMA Engine once on shutdown.
	-- This is a new bit added.
	*/
	hw->pfnWriteDevRegister(hw->adp, BCHP_MISC1_TX_DMA_CTRL, 0x0);

	/*
	-- Disable the RX3 DMA Engine once on Stop.
	-- This is a new bit added.
	*/
	hw->pfnWriteDevRegister(hw->adp, BCHP_MISC1_HIF_DMA_CTRL, 0x0);

	/*
	-- Clear the RunStop Bit For RX DMA Control
	*/
	hw->pfnWriteDevRegister(hw->adp, BCHP_MISC1_Y_RX_SW_DESC_LIST_CTRL_STS, 0x0);

	hw->pfnWriteDevRegister(hw->adp, BCHP_PRI_ARB_CONTROL_REGS_REFRESH_CTL_0, 0x0);

	/* * Wait for MEMC to become idle */
	pollCnt=0;
	while (1)
	{
		regVal = hw->pfnReadDevRegister(hw->adp, BCHP_DDR23_CTL_REGS_0_CTL_STATUS);

		if(regVal & BCHP_DDR23_CTL_REGS_0_CTL_STATUS_idle_MASK)
			break;

		pollCnt++;
		if(pollCnt >= 100)
			break;

		msleep_interruptible(1);
	}

	/*First Disable the AVD and ARM before disabling the DRAM*/
	regVal = hw->pfnReadDevRegister(hw->adp, BCHP_CLK_PM_CTRL);

	regVal = BCHP_CLK_PM_CTRL_DIS_ARM_CLK_MASK |
			 BCHP_CLK_PM_CTRL_DIS_AVD_CLK_MASK |
			 BCHP_CLK_PM_CTRL_DIS_AVD_108_CLK_MASK |
			 BCHP_CLK_PM_CTRL_DIS_AVD_216_CLK_MASK;

	hw->pfnWriteDevRegister(hw->adp, BCHP_CLK_PM_CTRL, regVal);

	/*
	-- Disable the interrupt after disabling the ARM and AVD.
	-- We should be able to access the registers because we still
	-- have not disabled the clock for blink block. We disable the
	-- blick 108 abd 216 clock at the end of this function.
	*/
	crystalhd_flea_clear_interrupts(hw);
	crystalhd_flea_disable_interrupts(hw);

	/*Now try disabling the DRAM.*/
	regVal = hw->pfnReadDevRegister(hw->adp, BCHP_DDR23_CTL_REGS_0_PARAMS2);

	regVal |= BCHP_DDR23_CTL_REGS_0_PARAMS2_clke_MASK;

	/* * disable CKE */
	hw->pfnWriteDevRegister(hw->adp, BCHP_DDR23_CTL_REGS_0_PARAMS2, regVal);

	/* * issue refresh command */
	hw->pfnWriteDevRegister(hw->adp, BCHP_DDR23_CTL_REGS_0_REFRESH_CMD, 0x60);

	pollCnt=0;
	while(1)
	{
		regVal = hw->pfnReadDevRegister(hw->adp, BCHP_DDR23_CTL_REGS_0_CTL_STATUS);

		if(!(regVal & BCHP_DDR23_CTL_REGS_0_CTL_STATUS_clke_MASK))
			break;

		pollCnt++;
		if(pollCnt >= 100)
			break;

		msleep_interruptible(1);
	}

	/* * Enable DDR clock, DM and READ_ENABLE pads power down and force into the power down */
	hw->pfnWriteDevRegister(hw->adp, BCHP_DDR23_PHY_BYTE_LANE_0_IDLE_PAD_CONTROL,
							BCHP_DDR23_PHY_BYTE_LANE_0_IDLE_PAD_CONTROL_idle_MASK |
							BCHP_DDR23_PHY_BYTE_LANE_0_IDLE_PAD_CONTROL_dm_iddq_MASK |
							BCHP_DDR23_PHY_BYTE_LANE_0_IDLE_PAD_CONTROL_dq_iddq_MASK |
							BCHP_DDR23_PHY_BYTE_LANE_0_IDLE_PAD_CONTROL_read_enb_iddq_MASK |
							BCHP_DDR23_PHY_BYTE_LANE_0_IDLE_PAD_CONTROL_dqs_iddq_MASK |
							BCHP_DDR23_PHY_BYTE_LANE_0_IDLE_PAD_CONTROL_clk_iddq_MASK);

	hw->pfnWriteDevRegister(hw->adp, BCHP_DDR23_PHY_BYTE_LANE_1_IDLE_PAD_CONTROL,
							BCHP_DDR23_PHY_BYTE_LANE_1_IDLE_PAD_CONTROL_idle_MASK |
							BCHP_DDR23_PHY_BYTE_LANE_1_IDLE_PAD_CONTROL_dm_iddq_MASK |
							BCHP_DDR23_PHY_BYTE_LANE_1_IDLE_PAD_CONTROL_dq_iddq_MASK |
							BCHP_DDR23_PHY_BYTE_LANE_1_IDLE_PAD_CONTROL_read_enb_iddq_MASK |
							BCHP_DDR23_PHY_BYTE_LANE_1_IDLE_PAD_CONTROL_dqs_iddq_MASK |
							BCHP_DDR23_PHY_BYTE_LANE_1_IDLE_PAD_CONTROL_clk_iddq_MASK);

	/* * Power down BL LDO cells */
	hw->pfnWriteDevRegister(hw->adp, BCHP_DDR23_PHY_BYTE_LANE_0_CLOCK_REG_CONTROL,
							BCHP_DDR23_PHY_BYTE_LANE_0_CLOCK_REG_CONTROL_pwrdn_MASK);

	hw->pfnWriteDevRegister(hw->adp, BCHP_DDR23_PHY_BYTE_LANE_1_CLOCK_REG_CONTROL,
							BCHP_DDR23_PHY_BYTE_LANE_1_CLOCK_REG_CONTROL_pwrdn_MASK);

	/* * Enable DDR control signal pad power down and force into the power down */
	hw->pfnWriteDevRegister(hw->adp, BCHP_DDR23_PHY_CONTROL_REGS_IDLE_PAD_CONTROL,
							BCHP_DDR23_PHY_CONTROL_REGS_IDLE_PAD_CONTROL_idle_MASK |
							BCHP_DDR23_PHY_CONTROL_REGS_IDLE_PAD_CONTROL_ctl_iddq_MASK);

	/* * Disable ddr phy clock */
	hw->pfnWriteDevRegister(hw->adp, BCHP_DDR23_PHY_CONTROL_REGS_CLK_PM_CTRL,
							BCHP_DDR23_PHY_CONTROL_REGS_CLK_PM_CTRL_DIS_DDR_CLK_MASK);

	/* * Disable PLL output */
	regVal = hw->pfnReadDevRegister(hw->adp, BCHP_DDR23_PHY_CONTROL_REGS_PLL_CONFIG);

	hw->pfnWriteDevRegister(hw->adp, BCHP_DDR23_PHY_CONTROL_REGS_PLL_CONFIG,
							regVal & ~BCHP_DDR23_PHY_CONTROL_REGS_PLL_CONFIG_ENB_CLKOUT_MASK);

	/* * Power down addr_ctl LDO cells */
	hw->pfnWriteDevRegister(hw->adp, BCHP_DDR23_PHY_CONTROL_REGS_CLOCK_REG_CONTROL,
							BCHP_DDR23_PHY_CONTROL_REGS_CLOCK_REG_CONTROL_pwrdn_MASK);

	/* * Power down the PLL */
	regVal = hw->pfnReadDevRegister(hw->adp, BCHP_DDR23_PHY_CONTROL_REGS_PLL_CONFIG);

	hw->pfnWriteDevRegister(hw->adp, BCHP_DDR23_PHY_CONTROL_REGS_PLL_CONFIG,
							regVal | BCHP_DDR23_PHY_CONTROL_REGS_PLL_CONFIG_PWRDN_MASK);

	/* shut down the PLL1 */
	regVal = hw->pfnReadDevRegister(hw->adp, BCHP_CLK_PLL1_CTRL);

	hw->pfnWriteDevRegister(hw->adp, BCHP_CLK_PLL1_CTRL,
							regVal | BCHP_CLK_PLL1_CTRL_POWERDOWN_MASK);

	hw->pfnWriteDevRegister(hw->adp, BCHP_CLK_PLL0_ARM_DIV,	0xff);

	regVal = hw->pfnReadDevRegister(hw->adp, BCHP_CLK_PM_CTRL);

	regVal |= BCHP_CLK_PM_CTRL_DIS_SUN_27_LOW_PWR_MASK |
			  BCHP_CLK_PM_CTRL_DIS_SUN_108_LOW_PWR_MASK |
			  BCHP_CLK_PM_CTRL_DIS_MISC_OTP_9_CLK_MASK |
			  BCHP_CLK_PM_CTRL_DIS_ARM_CLK_MASK |
			  BCHP_CLK_PM_CTRL_DIS_AVD_CLK_MASK |
			  BCHP_CLK_PM_CTRL_DIS_AVD_108_CLK_MASK |
			  BCHP_CLK_PM_CTRL_DIS_BLINK_108_CLK_MASK |
			  BCHP_CLK_PM_CTRL_DIS_MISC_108_CLK_MASK |
			  BCHP_CLK_PM_CTRL_DIS_BLINK_216_CLK_MASK |
			  BCHP_CLK_PM_CTRL_DIS_DDR_108_CLK_MASK |
			  BCHP_CLK_PM_CTRL_DIS_DDR_216_CLK_MASK |
			  BCHP_CLK_PM_CTRL_DIS_AVD_216_CLK_MASK |
			  BCHP_CLK_PM_CTRL_DIS_MISC_216_CLK_MASK |
			  BCHP_CLK_PM_CTRL_DIS_SUN_216_CLK_MASK;

	hw->pfnWriteDevRegister(hw->adp, BCHP_CLK_PM_CTRL, regVal);

	return true;
}
