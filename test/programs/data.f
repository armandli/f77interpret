C     DATA: every form of variable and value, conversions, repeats
      PROGRAM MAIN
      PARAMETER (N = 3, PI = 3.14159, IBIG = 100000)
      CHARACTER*(*) WORD
      LOGICAL YES
      PARAMETER (WORD = 'word', YES = .TRUE.)
      INTEGER I, IV(5), IM(2,3), IT(3,3), IS(10)
      INTEGER*1 B1, B2(2)
      INTEGER*2 H
      INTEGER*8 K
      REAL R, RV(4), BIG(IBIG)
      DOUBLE PRECISION D, D2
      COMPLEX C, C2
      COMPLEX*16 Z, Z2
      LOGICAL L, LV(4)
      LOGICAL*1 L1
      CHARACTER*5 S, SV(4), T, SUB(2), ONE
      CHARACTER*3 HOLL
      DATA I, IV /7, 2.9, -2.9, 1.5D1, (3.9, 1.0), N/
      DATA ((IM(I, J), J = 1, 3), I = 1, 2) /1, 2, 3, 4, 5, 6/
      DATA ((IT(I, J), J = I, N), I = 1, N) /6*4/
      DATA (IS(I), IS(11 - I), I = 1, 5, 2) /1, 10, 3, 8, 5, 6/
      DATA (IS(2*I**2/2), I = 2, 2) /44/
      DATA B1, B2, H, K /Z'FF', B'101', O'17', Z'FFFF', Z'FFFFFFFF'/
      DATA R /5/, RV /PI, -0.0, 1D-1, (2.5, 9.0)/, D /0.1/, D2 /-0.1D0/
      DATA (BIG(I), I = 1, IBIG, 2) /50000*1.5/
      DATA C, C2 /2, (1.5, -2.5D0)/, Z /0.1/, Z2 /(0.1, 1D-1)/
      DATA L, LV, L1 /YES, 2*.FALSE., 2*.TRUE., .TRUE./
      DATA S, SV /'toolong', 2*'ab', WORD, 'cut'(1:2)/
      DATA T(2:4) /'xyz'/, (SUB(I)(I:I + 1), I = 1, 2) /'12', '3'/
      DATA HOLL /5HABCDE/, ONE(5:5) /'e'/
      INTEGER J /11/, JV(4) /2*3, 2*-4/
      CHARACTER*4 INIT /'in'/, INITS(2)*3 /'abcd', 'e'/
      REAL HR
      INTEGER HI, HI2
      DOUBLE PRECISION HD
      LOGICAL HL, HF
      DATA HI, HI2, HR, HD /4HABCD, 1HA, 4HABCD, 8HABCDEFGH/
      DATA HL, HF /1HA, 1HB/
C     of two values the first in the source counts, in one list the last
      DATA P /1.0/, P /2.0/, Q, Q /3.0, 4.0/
      DATA IFINAL, NONE /-2147483648, 0*5, 1/
      PRINT *, I, IV
      PRINT *, IM
      PRINT *, IT
      PRINT *, IS
      PRINT *, B1, B2, H, K
      PRINT *, R, RV, D, D2
      PRINT *, BIG(1), BIG(2), BIG(99999), BIG(100000)
      PRINT *, C, C2, Z, Z2
      PRINT *, L, LV, L1
      PRINT *, S, '|', SV, '|', T, '|', SUB, '|', HOLL, '|', ONE
      PRINT *, J, JV, INIT, INITS, '|'
      PRINT *, HI, HI2, HR, HD, HL, HF
      PRINT *, P, Q, IFINAL, NONE
C     declarations, wherever they stand
      IF (I .EQ. 0) THEN
        DATA M1 /21/
      END IF
      DO 10 I = 1, 2
      PRINT *, M1, M2
      M2 = M2 + 1
   10 DATA M2 /22/
      CALL COUNT
      CALL COUNT
      CALL COUNT
      END
C     a value once, before the program starts
      SUBROUTINE COUNT
      CHARACTER*3 NAME(3)
      INTEGER CALLS
      SAVE CALLS
      DATA CALLS /0/, NAME /'one', 'two', 'six'/
      CALLS = CALLS + 1
      PRINT *, CALLS, NAME(CALLS)
      NAME(3) = 'III'
      END
