/*
  device_db.cpp
  part of ATmegaProg-fixture (derived from rocob/ATmegaProg)

  Device signature table and lookup, moved verbatim from avr_setup.h.
*/

#include <string.h>
#include "../hal/pgm_compat.h"
#include "types.h"
#include "device_db.h"

const AVRDevice signatureTable[] PROGMEM = {

  //***************************************************************************
  //* MCS-51               Old AT89 non AVR models                            *
  //***************************************************************************


  // AT89 (DIP40, TQFP44, PLCC44)
  {0x51, 0x06, 0 , 0 , "AT89S51"        },  // 0x000, 0x100, 0x200
  {0x51, 0x07, 0 , 0 , "AT89C51RC"      },  // 0x000, 0x100, 0x200
  {0x52, 0x06, 0 , 0 , "AT89S52"        },  // 0x000, 0x100, 0x200
  {0x55, 0x06, 0 , 0 , "AT89C55WD"      },  // 0x000, 0x100, 0x200
  {0x61, 0x06, 0 , 0 , "AT89LS51"       },  // 0x000, 0x100, 0x200
  {0x62, 0x06, 0 , 0 , "AT89LS52"       },  // 0x000, 0x100, 0x200
  {0x63, 0x00, 0 , 0 , "AT89LS53"       },  // 0x30, 0x31
  {0x53, 0x00, 0 , 0 , "AT89S53"        },  // 0x30, 0x31
  {0x72, 0x00, 0 , 0 , "AT89S8252"      },  // 0x30, 0x31
  {0x73, 0x00, 0 , 0 , "AT89S8253"      },  // 0x30, 0x31

  {0x51, 0xFF, 0 , 0 , "AT89C51"        },  // 0x30, 0x31, 0x32
  {0x51, 0x05, 0 , 0 , "AT89C51-5"      },  // 0x30, 0x31, 0x32
  {0x52, 0xFF, 0 , 0 , "AT89C52"        },  // 0x30, 0x31, 0x32
  {0x52, 0x05, 0 , 0 , "AT89C52-5"      },  // 0x30, 0x31, 0x32
  {0x55, 0xFF, 0 , 0 , "AT89C55"        },  // 0x30, 0x31, 0x32
  {0x55, 0x05, 0 , 0 , "AT89C55-5"      },  // 0x30, 0x31, 0x32

  {0x61, 0xFF, 0 , 0 , "AT89LV51"       },  // 0x30, 0x31, 0x32
  {0x62, 0xFF, 0 , 0 , "AT89LV52"       },  // 0x30, 0x31, 0x32
  {0x65, 0xFF, 0 , 0 , "AT89LV55"       },  // 0x30, 0x31, 0x32
  {0x54, 0x05, 0 , 0 , "AT89LP51"       },  // 0x00, 0x01, 0x02
  {0x54, 0x06, 0 , 0 , "AT89LP52"       },  // 0x00, 0x01, 0x02
  {0x32, 0xFC, 0 , 0 , "AT89LP3240"     },  // 0x00, 0x01, 0x02
  {0x64, 0xFF, 0 , 0 , "AT89LP6440"     },  // 0x00, 0x01, 0x02

  // AT89 (DIP14, TSSOP14)
  {0x27, 0xFF, 0 , 0 , "AT89LP213"      },  // 0x00, 0x01, 0x02
  {0x28, 0xFF, 0 , 0 , "AT89LP214"      },  // 0x00, 0x01, 0x02

  // AT89 (DIP16, SOIC16, TSSOP16)
  {0x29, 0xFF, 0 , 0 , "AT89LP216"      },  // 0x00, 0x01, 0x02

  // AT89 (DIP20, SOIC20)
  {0x11, 0x00, 0 , 0 , "AT89C1051"      },  // 0x00, 0x01
  {0x21, 0x00, 0 , 0 , "AT89C2051"      },  // 0x00, 0x01
  {0x41, 0x00, 0 , 0 , "AT89C4051"      },  // 0x00, 0x01
  {0x23, 0xFF, 0 , 0 , "AT89S2051"      },  // 0x00, 0x01, 0x02
  {0x43, 0xFF, 0 , 0 , "AT89S4051"      },  // 0x00, 0x01, 0x02
  {0x25, 0xFF, 0 , 0 , "AT89LP2052"     },  // 0x00, 0x01, 0x02
  {0x45, 0xFF, 0 , 0 , "AT89LP4052"     },  // 0x00, 0x01, 0x02

  // AT89 (DIP28, TQFP32, PLCC32, MLF32)
  {0x40, 0xFF, 0 , 0 , "AT89LP428"      },  // 0x00, 0x01, 0x02
  {0x42, 0xFF, 0 , 0 , "AT89LP828"      },  // 0x00, 0x01, 0x02





  //***************************************************************************
  //* AVR                       Old AT90 models                               *
  //***************************************************************************
  
  // AT90 (DIP20, SOIC20)
  {0x90, 0x01, 2 , 0 , "AT90S1200/A"    },  // chip erase no polling
  {0x91, 0x01, 2 , 0 , "AT90S2313"      },  // 
  
  // AT90 (DIP8, SOIC8)
  {0x91, 0x02, 5 , 0 , "AT90S2323"      },  // 
  {0x91, 0x03, 5 , 0 , "AT90S2343"      },  // 

  // AT90 (DIP28, TQFP32)
  {0x91, 0x05, 1 , 0 , "AT90S2333"      },  // 
  {0x92, 0x03, 1 , 0 , "AT90S4433"      },  // 

  // AT90 (DIP40, TQFP44, PLCC44)
  {0x92, 0x01, 7 , 0 , "AT90S4414"      },  // 
  {0x93, 0x01, 7 , 0 , "AT90S8515"      },  // 
  {0x92, 0x02, 6 , 0 , "AT90S4434"      },  // 
  {0x93, 0x03, 6 , 0 , "AT90S8535"      },  // 

  // AT90 (USB)
  {0x93, 0x82, 0 , 0 , "AT90USB82"      },  // QFN32
  {0x94, 0x82, 0 , 0 , "AT90USB162"     },  // QFN32, TQFP32
  {0x96, 0x82, 0 , 0 , "AT90USB646/7"   },  // QFN64, TQFP64
  {0x97, 0x82, 0 , 0 , "AT90USB1286/7"  },  // QFN64, TQFP64, VQFN64

  /* AT90 (CAN)
    0x1e 0x95 0x81; AT90CAN32 TQFP64
    0x1e 0x96 0x81; AT90CAN64 TQFP64
    0x1e 0x97 0x81; AT90CAN128 TQFP64
  */

  /* AT90 (PWM)
    0x1e 0x93 0x88; AT90PWM81 QFN32, SOIC20
    0x1e 0x94 0x8b; AT90PWM161 QFN32, SOIC20
    0x1e 0x93 0x83; AT90PWM1 QFN32, SOIC24
    0x1e 0x93 0x81; AT90PWM2 SOIC24
    0x1e 0x93 0x83; AT90PWM2B SOIC32, SOIC24
    0x1e 0x93 0x81; AT90PWM3 QFN32, SOIC32
    0x1e 0x93 0x83; AT90PWM3B QFN32, SOIC32
    0x1e 0x94 0x83; AT90PWM216 SOIC24
                    AT90PWM316 QFN32, SOIC32
  */


  //***************************************************************************
  //* AVR                       ATtiny models                                 *
  //***************************************************************************

  // ATtiny 28 (DIP28)
  {0x91, 0x07, 1 , 0 , "ATtiny28L/V"    },  // HVPP only (avrdude prog_modes PM_HVPP)

  // ATtiny 48 / 88 (DIP28)
  {0x92, 0x09, 1 , 0 , "ATtiny48"       },  // ISP + HVPP (avrdude PM_ISP|PM_HVPP)
  {0x93, 0x11, 1 , 0 , "ATtiny88"       },
  
  // ATtiny 2313 / 4313 (DIP20)
  {0x91, 0x0A, 2 , 0 , "ATtiny2313/A"   },
  {0x92, 0x0D, 2 , 0 , "ATtiny4313"     },  // ISP + HVPP

  // ATtiny 26 / 261 / 461 / 861 (DIP20)
  {0x91, 0x09, 3 , 0 , "ATtiny26/L"     },  // ISP + HVPP
  {0x91, 0x0C, 3 , 0 , "ATtiny261/A"    },
  {0x92, 0x08, 3 , 0 , "ATtiny461/A"    },
  {0x93, 0x0D, 3 , 0 , "ATtiny861/A"    },

  // ATtiny 24 / 44 / 84 (DIP14)
  {0x91, 0x0B, 4 , 0 , "ATtiny24/A/V"   },
  {0x92, 0x07, 4 , 0 , "ATtiny44/A/V"   },
  {0x93, 0x0C, 4 , 0 , "ATtiny84/A/V"   },  // ISP + HVSP

  // ATtiny 11 / 12 (DIP8)
  {0x90, 0x04, 5 , 0 , "ATtiny11/L"     },  // HVSP only (avrdude PM_HVSP)
  {0x90, 0x05, 5 , 0 , "ATtiny12/L/V"   },  // ISP + HVSP

  // ATtiny 15 (DIP8)
  // HVSP SCI is PB3 (physical pin 2): 16 SCI pulses per internal clock
  // (ATtiny15L datasheet DS1187H; avrdude t15 sets latchcycles=16).
  {0x90, 0x06, 5 , 0 , "ATtiny15/L"     },  // ISP + HVSP (16-pulse SCI mode)

  // ATtiny 13A (DIP8)
  {0x90, 0x07, 5 , 0 , "ATtiny13/A"     },  // ISP + HVSP

  // ATtiny 22 (DIP8)
  {0x91, 0x06, 5 , 0 , "ATtiny22/L"     },  // ISP + HVSP

  // ATtiny 25 / 45 / 85 (DIP8)
  {0x91, 0x08, 5 , 0 , "ATtiny25/V"     },  // ISP + HVSP
  {0x92, 0x06, 5 , 0 , "ATtiny45/V"     },
  {0x93, 0x0B, 5 , 0 , "ATtiny85/V"     },

  /* others models - unsorted
  {0x92, 0x0C, 0 , 0 , "ATtiny43U"      },  // SO20
  {0x93, 0x87, 0 , 0 , "ATtiny87"       },  // SO20
  {0x94, 0x87, 0 , 0 , "ATtiny167"      },  // SO20
  {0x92, 0x15, 0 , 0 , "ATtiny441"      },  // SO14
  {0x93, 0x15, 0 , 0 , "ATtiny841"      },  // SO14
  {0x93, 0x14, 0 , 0 , "ATtiny828"      },  // TQFP32
  {0x94, 0x12, 0 , 0 , "ATtiny1634"     },  // SO20
  */


  //***************************************************************************
  //* AVR                       ATmega models                                 *
  //***************************************************************************

  // ATmega 8 (DIP28, TQFP32)
  {0x93, 0x07, 1 , 0 , "ATmega8/L/A"    },  // DIP28, TQFP32, QFN32, VQFN32, MLF32

  // ATmega 48 / 88 / 168 / 328 (DIP28, TQFP32)
  {0x92, 0x05, 1 , 0 , "ATmega48/A"     },
  {0x92, 0x0A, 1 , 0 , "ATmega48P"      },
  {0x92, 0x10, 1 , 0 , "ATmega48PB"     },
  {0x93, 0x0A, 1 , 0 , "ATmega88/A"     },
  {0x93, 0x0F, 1 , 0 , "ATmega88P"      },
  {0x93, 0x16, 1 , 0 , "ATmega88PB"     },
  {0x94, 0x06, 1 , 0 , "ATmega168/A"    },
  {0x94, 0x0B, 1 , 0 , "ATmega168P"     },
  {0x94, 0x15, 1 , 0 , "ATmega168PB"    },
  {0x95, 0x14, 1 , 0 , "ATmega328"      },
  {0x95, 0x0F, 1 , 0 , "ATmega328P"     },  // ISP + HVPP
  {0x95, 0x16, 1 , 0 , "ATmega328PB"    },

  // ATmega 161 / 163 / 323 (DIP40)
  {0x94, 0x01, 0 , 0 , "ATmega161/L"    },  // DIP40, TQFP44
  {0x94, 0x02, 0 , 0 , "ATmega163/L"    },  // DIP40, TQFP44
  {0x95, 0x01, 0 , 0 , "ATmega323/L"    },  // DIP40, TQFP44

  // ATmega 16 / 32 / 8535 (DIP40)
  {0x94, 0x03, 6 , 0 , "ATmega16/L/A"   },  // DIP40, TQFP44, VQFN44, MLF44
  {0x95, 0x02, 6 , 0 , "ATmega32/L/A"   },  // DIP40, TQFP44, VQFN44, MLF44
  {0x93, 0x08, 6 , 0 , "ATmega8535/L"   },  // DIP40, TQFP44, PLCC44, QFN44, VFQFN44, MLF44
  
  // ATmega 162 / 8515  (DIP40)
  {0x94, 0x04, 7 , 0 , "ATmega162/V"    },  // DIP40, TQFP44, VFQFN44
  {0x93, 0x06, 7 , 0 , "ATmega8515/L"   },  // DIP40, TQFP44, PLCC44, QFN44, VFQFN44, MLF44

  // ATmega 164 / 324 / 644 / 1284 (DIP40)
  {0x94, 0x0A, 6 , 0 , "ATmega164P/PA"  },  // ISP + HVPP
  {0x94, 0x0F, 6 , 0 , "ATmega164A"     },
  {0x95, 0x08, 6 , 0 , "ATmega324P"     },
  {0x95, 0x15, 6 , 0 , "ATmega324A"     },
  {0x95, 0x11, 6 , 0 , "ATmega324PA"    },
  {0x95, 0x17, 6 , 0 , "ATmega324PB"    },
  {0x96, 0x0A, 6 , 0 , "ATmega644P/PA"  },
  {0x96, 0x09, 6 , 0 , "ATmega644A"     },
  {0x97, 0x05, 6 , 0 , "ATmega1284P"    },
  {0x97, 0x06, 6 , 0 , "ATmega1284"     },
  
  // special models
  // 0x93, 0x10, ATmega8HVA   WFLGA36, TSSOP28
  // 0x94, 0x0C, ATmega16HVA  WFLGA36, TSSOP28
  // 0x94, 0x0D, ATmega16HVB  TFSOP44
  // 0x95, 0x10, ATmega32HVB  TFSOP44
  // 0x95, 0x13, ATmega32HVE2 VFQFN48
  // 0x96, 0x10, ATmega64HVE2 VFQFN48

  // 0x1e 0x94 0x84;  ATmega16M1  TQFP32, QFN32
  // 0x1e 0x95 0x84;  ATmega32M1  TQFP32, QFN32
  // 0x1e 0x95 0x86;  ATmega32C1  TQFP32, QFN32, VQFN32
  // 0x1e 0x96 0x84;  ATmega64M1  TQFP32, QFN32, VQFN32
  // 0x1e 0x96 0x86;  ATmega64C1  TQFP32, QFN32, VQFN32
  // 

  //***************************************************************************
  //* AVR                     BIG ATmega models                               *
  //***************************************************************************

  // ATmega 406 (LQFP48) with 4 cells battery managment
  {0x95, 0x07, 0 , 0 , "ATmega406"      },  // atyp with 40kB flash

  // ATmega 64 / 128 (TQFP64)
  {0x97, 0x01, 0 , 0 , "ATmega103"      },

  {0x96, 0x02, 0 , 0 , "ATmega64/64A"   },  // TQFP64, QFN64, VQFN64, MLF64 (64 and 64A share signature)
  {0x97, 0x02, 0 , 0 , "ATmega128/L"    },  // TQFP64, MLF64
  
  {0x97, 0x04, 0 , 0 , "ATmega1281"     }, // TQFP64, QFN64, MLF64
  {0x98, 0x02, 0 , 0 , "ATmega2561"     }, // TQFP64, QFN64, MLF64
  
  {0x94, 0x05, 0 , 0 , "ATmega169/L/V"  },
  {0x94, 0x11, 0 , 0 , "ATmega169A"     },
  {0x95, 0x03, 0 , 0 , "ATmega329/V"    },
  {0x95, 0x0B, 0 , 0 , "ATmega329P"     },
  {0x96, 0x03, 0 , 0 , "ATmega649/V"    },
  {0x96, 0x0B, 0 , 0 , "ATmega649P"     },
  
  {0x94, 0x07, 0 , 0 , "ATmega165/V"    },
  {0x94, 0x10, 0 , 0 , "ATmega165P"     },
  {0x95, 0x05, 0 , 0 , "ATmega325/V"    },
  {0x95, 0x0D, 0 , 0 , "ATmega325P"     },
  {0x96, 0x05, 0 , 0 , "ATmega645/V"    },
  {0x96, 0x0D, 0 , 0 , "ATmega645P"     },
  
  // ATmega 640 / 1280 / 2560 (TQFP100)
  {0x96, 0x08, 0 , 0 , "ATmega640"      },  // TQFP100, CBGA100, TFBGA100
  {0x97, 0x03, 0 , 0 , "ATmega1280"     },  // TQFP100, CBGA100
  {0x98, 0x01, 0 , 0 , "ATmega2560"     },  // TQFP100, CBGA100

  {0x95, 0x04, 0 , 0 , "ATmega3290/V"   },
  {0x95, 0x0C, 0 , 0 , "ATmega3290P"    },
  {0x96, 0x04, 0 , 0 , "ATmega6490/V"   },
  {0x96, 0x0C, 0 , 0 , "ATmega6490P"    },
  
  {0x95, 0x06, 0 , 0 , "ATmega3250/A"   },
  {0x95, 0x0E, 0 , 0 , "ATmega3250P"    },
  {0x96, 0x06, 0 , 0 , "ATmega6450/A"   },
  {0x96, 0x0E, 0 , 0 , "ATmega6450P"    },
  
  // USB models
  {0x93, 0x89, 0 , 0 , "ATmega8U2"      },  // TQFP32, QFN32, LQFP32, VQFN32
  {0x94, 0x89, 0 , 0 , "ATmega16U2"     },  // TQFP32, QFN32
  {0x95, 0x8A, 0 , 0 , "ATmega32U2"     },  // TQFP32, QFN32
  {0x94, 0x88, 0 , 0 , "ATmega16U4"     },  // TQFP44, QFN44, VQFN44
  {0x95, 0x87, 0 , 0 , "ATmega32U4"     },  // TQFP44, QFN44

  /* special models for in-vehicle LIN networks
    0x1e 0x93 0x0a; ATA6612C    VFQFN48 (mega88)
    0x1e 0x94 0x06; ATA6613C    VFQFN48 (mega168)
    0x1e 0x95 0x0F; ATA6614Q    VFQFN48 (mega328P)
    0x1e 0x93 0x87; ATA6616C    VFQFN38
    0x1e 0x94 0x87; ATA6617C    VFQFN38
    0x1e 0x94 0x87; ATA5505     VFQFN38
    0x1e 0x94 0x87; ATA664251   VFQFN38
    
  */

  //***************************************************************************
  //*                        ATtiny new TPI models                            *
  //***************************************************************************

  // ATtiny 102 / 104 (TPI)
  {0x90, 0x0C, 8 , 0 , "ATtiny102"      },  // SO8 - is being prepared
  {0x90, 0x0B, 9 , 0 , "ATtiny104"      },  // SO14

  // ATtiny 4 / 5 / 9 / 10 / 20 / 40 (TPI, XPROG adapter profile 11)
  {0x8F, 0x0A, 11, 0 , "ATtiny4"        },  // SOT23-6
  {0x8F, 0x09, 11, 0 , "ATtiny5"        },  // SOT23-6
  {0x90, 0x08, 11, 0 , "ATtiny9"        },  // SOT23-6
  {0x90, 0x03, 11, 0 , "ATtiny10"       },  // SOT23-6
  {0x91, 0x0F, 11, 0 , "ATtiny20"       },  // SO14, TSSOP14
  {0x92, 0x0E, 11, 0 , "ATtiny40"       },  // SO20, TSSOP20
  
  // Logic Green parts
  {0x93, 0x0F, 1 , 0 , "LGT8F88P"       },  // same as ATmega88P
  {0x94, 0x0B, 1 , 0 , "LGT8F168P"      },  // same as ATmega168P
  {0x95, 0x0F, 1 , 0 , "LGT8F328P"      }   // same as ATmega328P
};

const int deviceCount = sizeof(signatureTable) / sizeof(AVRDevice);

bool findDevice(uint8_t s2, uint8_t s3, char* nameOut) {
  for (int i = 0; i < deviceCount; i++) {
    // Read bytes directly from flash
    uint8_t b2 = pgm_read_byte(&(signatureTable[i].sig2));
    uint8_t b3 = pgm_read_byte(&(signatureTable[i].sig3));

    if (b2 == s2 && b3 == s3) {
      // Copy the string from flash into RAM for display
      strcpy_P(nameOut, signatureTable[i].name);
      return true;
    }
  }
  return false;
}
