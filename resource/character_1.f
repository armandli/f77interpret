C     CHARACTERS: substrings, concatenation, comparison, the intrinsic
C     functions, functions and dummies with length *(*)
      PROGRAM CHARS
      CHARACTER*20 TEXT, REVERS*20, UPPER*20
      CHARACTER DAYS(7)*3, LINE*30
      INTEGER I, LENGTH
      LOGICAL PALIN
      EXTERNAL REVERS, UPPER, LENGTH, PALIN
      DATA DAYS /'MON', 'TUE', 'WED', 'THU', 'FRI', 'SAT', 'SUN'/
      TEXT = 'Hello, World'
      PRINT *, '[', TEXT, ']', LEN(TEXT), LENGTH(TEXT)
      PRINT *, TEXT(1:5), '|', TEXT(8:), '|', TEXT(:1), '|', TEXT(3:3)
      TEXT(8:12) = 'There'
      PRINT *, TEXT
      PRINT *, 'INDEX', INDEX(TEXT, 'e'), INDEX(TEXT, 'The'),
     &         INDEX(TEXT, 'x')
      PRINT *, 'CODES', ICHAR('A'), ' ', CHAR(ICHAR('A') + 25)
      PRINT *, 'UPPER ', UPPER(TEXT)
      PRINT *, 'REVERSED ', REVERS(TEXT(1:LENGTH(TEXT)))
      PRINT *, 'ORDER', LGE('B', 'A'), LGT('A', 'A'), LLE('A', 'B'),
     &         LLT('AB', 'A')
C     a line made of the second letters of the days
      LINE = ' '
      DO 10 I = 1, 7
10      LINE(2 * I:2 * I) = DAYS(I)(2:2)
      PRINT *, LINE, '<'
      PRINT *, (DAYS(I) // '-', I = 1, 7)
      PRINT *, PALIN('A MAN A PLAN A CANAL PANAMA'), PALIN('FORTRAN')
      END
C     the length without the blanks at the end
      INTEGER FUNCTION LENGTH(S)
      CHARACTER*(*) S
      DO 10 LENGTH = LEN(S), 1, -1
        IF (S(LENGTH:LENGTH) .NE. ' ') RETURN
10    CONTINUE
      LENGTH = 0
      END
      CHARACTER*(*) FUNCTION REVERS(S)
      CHARACTER*(*) S
      INTEGER I
      REVERS = ' '
      DO 10 I = 1, MIN(LEN(S), LEN(REVERS))
10      REVERS(I:I) = S(LEN(S) + 1 - I:LEN(S) + 1 - I)
      END
      CHARACTER*(*) FUNCTION UPPER(S)
      CHARACTER*(*) S
      CHARACTER*26 LOW, UP
      PARAMETER (LOW = 'abcdefghijklmnopqrstuvwxyz')
      PARAMETER (UP = 'ABCDEFGHIJKLMNOPQRSTUVWXYZ')
      INTEGER I, K
      UPPER = S
      DO 10 I = 1, MIN(LEN(S), LEN(UPPER))
        K = INDEX(LOW, S(I:I))
        IF (K .GT. 0) UPPER(I:I) = UP(K:K)
10    CONTINUE
      END
C     whether S is the same backwards, blanks left out
      LOGICAL FUNCTION PALIN(S)
      CHARACTER*(*) S
      INTEGER I, J
      I = 1
      J = LEN(S)
      PALIN = .TRUE.
10    IF (I .GE. J) RETURN
      IF (S(I:I) .EQ. ' ') THEN
        I = I + 1
      ELSE IF (S(J:J) .EQ. ' ') THEN
        J = J - 1
      ELSE IF (S(I:I) .NE. S(J:J)) THEN
        PALIN = .FALSE.
        RETURN
      ELSE
        I = I + 1
        J = J - 1
      END IF
      GO TO 10
      END
