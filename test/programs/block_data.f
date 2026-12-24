C     DATA for COMMON: BLOCK DATA before and after, DATA in the main
C     program, in a subroutine that runs and in one that does not
      BLOCK DATA
      COMMON /FIRST/ A, B(3), NAME
      CHARACTER*4 NAME(2)
      DATA A, B /1.0, 2*2.0, 3.0/, NAME /'left', 'rt'/
      END
      PROGRAM MAIN
      COMMON /FIRST/ X(4), WORDS
      CHARACTER*8 WORDS
      COMMON /SECOND/ I(4), J
      COMMON /THIRD/ K
      COMMON /FOURTH/ L(3)
      COMMON /FIFTH/ LONG(100)
      COMMON BLANK
      EXTERNAL TABLES
      DATA K /33/, BLANK /4.5/
      PRINT *, X, WORDS
      PRINT *, I, J
      PRINT *, K, L, BLANK
      PRINT *, LONG(1), LONG(2), LONG(100)
      CALL FOUR
      CALL FOUR
      END
      SUBROUTINE FOUR
      COMMON /FOURTH/ L, M, N
      DATA M, L /42, 41/
      N = N + 1
      PRINT *, L, M, N
      END
      SUBROUTINE UNUSED
      COMMON /FIFTH/ LONG(2)
      DATA LONG(2) /52/, LOCAL /1/
      PRINT *, LONG, LOCAL
      END
      BLOCK DATA TABLES
      PARAMETER (N = 4)
      INTEGER TABLE
      DIMENSION TABLE(N)
      SAVE
      COMMON /SECOND/ TABLE, LAST
      COMMON /NOBODY/ Z
      DATA TABLE /N*N/, LAST /Z'1F'/, Z /9.0/
      END
