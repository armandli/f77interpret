      INTEGER*1 I1
      INTEGER*2 I2
      INTEGER I4
      INTEGER*8 I8
      REAL R
      DOUBLE PRECISION D
      COMPLEX C
      COMPLEX*16 Z
      LOGICAL*1 L1
      LOGICAL*2 L2
      LOGICAL L4
      LOGICAL*8 L8
      CHARACTER*5 S
      I1=-128
      I2=-32768
      I4=-2147483647-1
      I8=123
      R=1.5
      D=2.5D0
      C=(1.0,-2.0)
      Z=(1.0D0,-2.0D0)
      L1=.TRUE.
      L2=.FALSE.
      L4=.TRUE.
      L8=.TRUE.
      S='ab'
      PRINT *,I1
      PRINT *,I2
      PRINT *,I4
      PRINT *,I8
      PRINT *,R
      PRINT *,D
      PRINT *,C
      PRINT *,Z
      PRINT *,L1
      PRINT *,L2
      PRINT *,L4
      PRINT *,L8
      PRINT *,S
      PRINT *,S,S
      PRINT *,S,I4,S
      PRINT *,I4,S,I4
      PRINT *,S,S,R,S
      PRINT *,C,S,C
      PRINT *,C,Z
      PRINT *,L4,S,L4,I4
      PRINT *,I1,I2,I4,I8
      PRINT *,R,D
      PRINT *
      PRINT *,''
      PRINT *,'','a'
      PRINT *,S(1:2)//'x','it''s'
      WRITE(*,*) 1,2
      WRITE(6,*) 1.0,2D0
      WRITE(6,*)
      END
